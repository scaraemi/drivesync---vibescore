/*
 * SPDX-License-Identifier: GPL-3.0-only
 * MuseScore-Studio-CLA-applies
 *
 * MuseScore Studio
 * Music Composition & Notation
 *
 * Copyright (C) 2026 MuseScore Limited and others
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 3 as
 * published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include "editmeters.h"

#include <algorithm>
#include <iterator>
#include <map>
#include <numeric>

#include "addremoveelement.h"
#include "editmeasures.h"
#include "editsystemlocks.h"
#include "inserttime.h"

#include "../dom/chord.h"
#include "../dom/durationtype.h"
#include "../dom/factory.h"
#include "../dom/layoutbreak.h"
#include "../dom/masterscore.h"
#include "../dom/measure.h"
#include "../dom/note.h"
#include "../dom/range.h"
#include "../dom/rest.h"
#include "../dom/segment.h"
#include "../dom/sig.h"
#include "../dom/spanner.h"
#include "../dom/staff.h"
#include "../dom/systemlock.h"
#include "../dom/tie.h"
#include "../dom/timesig.h"
#include "../dom/tremolotwochord.h"

using namespace mu::engraving;

// Longer than seven measures of 4/4 there is no room on a line: then the measures end where most of the barlines meet,
// and a note of the other staves that goes over there is split and tied
static const Fraction MAX_LENGTH(7, 1);
static const Fraction COMFORTABLE_LENGTH(4, 1);

std::vector<TDuration> EditMeters::durations(const Staff* staff, const Measure* measure, const Fraction& tick, const Fraction& length,
                                             bool isRest, int maxDots)
{
    const TimeSigFrac sig = staff->meterSig(measure);
    const Fraction rtick = tick - staff->meterBar(measure, tick).start;
    std::vector<TDuration> result;
    if (length <= Fraction(0, 1)) {
        return result;
    }
    if (sig.isCompound()) {
        splitCompoundBeatsForList(&result, length, isRest, rtick, sig, maxDots);
    } else {
        populateRhythmicList(&result, length, isRest, rtick, sig, maxDots);
    }
    return result;
}

EditMeters::Measures EditMeters::polymetricMeasures(const MasterScore* score, const Fraction& tick)
{
    Measures result;
    for (const Measure* m = score->tick2measure(tick); m; m = m->nextMeasure()) {
        if (m->isPolymetric()) {
            result.insert(m);
        }
    }
    return result;
}

int EditMeters::measuresToMeeting(const Measure* measure)
{
    const int length = measure->timesig().ticks();
    if (!measure->isPolymetric() || length <= 0) {
        return 1;
    }
    int64_t meeting = length;
    for (const Staff* staff : measure->score()->staves()) {
        meeting = std::lcm(meeting, int64_t(std::max(staff->meterSig(measure).ticks(), 1)));
        if (meeting > MAX_LENGTH.ticks()) {
            return 1;
        }
    }
    return int(meeting / length);
}

//! The measures of the score to make into one
static int measuresToJoin(const Measure* measure)
{
    const int meeting = EditMeters::measuresToMeeting(measure);
    if (meeting > 1 || !measure->isPolymetric()) {
        return meeting;
    }
    const int length = std::max(measure->timesig().ticks(), 1);
    int result = 1;
    size_t mostStaves = 0;
    for (int count = 1; count * length <= MAX_LENGTH.ticks(); ++count) {
        size_t staves = 0;
        for (const Staff* staff : measure->score()->staves()) {
            staves += (count * length) % std::max(staff->meterSig(measure).ticks(), 1) == 0;
        }
        if (staves > mostStaves || (staves == mostStaves && count * length <= COMFORTABLE_LENGTH.ticks())) {
            mostStaves = staves;
            result = count;
        }
    }
    return result;
}

static void setSig(Staff* staff, const Fraction& tick, const Fraction& sig)
{
    Score* score = staff->score();
    Measure* measure = score->tick2measure(tick);
    if (!measure || measure->tick() != tick) {
        return;
    }

    const bool own = sig.isValid() && sig.isNotZero() && !sig.identical(measure->timesig());
    const Fraction newSig = own ? sig : measure->timesig();
    const TimeSig* current = staff->timeSig(tick);
    if (current && current->ownMeter() == own && current->sig().identical(newSig) && !current->isLocal()) {
        return;
    }

    Segment* segment = measure->undoGetSegment(SegmentType::TimeSig, tick);
    if (TimeSig* ts = toTimeSig(segment->element(staff->idx() * VOICES))) {
        ts->undoChangeProperty(Pid::TIMESIG_TYPE, int(TimeSigType::NORMAL));
        ts->undoChangeProperty(Pid::TIMESIG, newSig);
        ts->undoChangeProperty(Pid::NUMERATOR_STRING, String());
        ts->undoChangeProperty(Pid::DENOMINATOR_STRING, String());
        ts->undoChangeProperty(Pid::TIMESIG_STRETCH, Fraction(1, 1));
        ts->undoChangeProperty(Pid::GROUP_NODES, GroupNodes());
        ts->undoChangeProperty(Pid::OWN_METER, own);
        return;
    }

    TimeSig* ts = Factory::createTimeSig(segment);
    ts->setTrack(staff->idx() * VOICES);
    ts->setParent(segment);
    ts->setSig(newSig);
    ts->setOwnMeter(own);
    score->doUndoAddElement(ts);
}

//! Where a staff has barlines, its own and those of the score
static std::set<Fraction> barlineTicks(const Staff* staff, const Fraction& from)
{
    std::set<Fraction> result;
    for (const Measure* m = staff->score()->tick2measure(from); m; m = m->nextMeasure()) {
        result.insert(m->tick());
        for (Fraction tick = staff->meterBar(m, m->tick()).end; tick < m->endTick();) {
            result.insert(tick);
            const Fraction next = staff->meterBar(m, tick).end;
            IF_ASSERT_FAILED(next > tick) {
                break;
            }
            tick = next;
        }
    }
    return result;
}

static void joinAtFormerBarlines(MasterScore* score, const Staff* staff, const Fraction& from, const std::set<Fraction>& barlines);

void EditMeters::setMeter(Score* score, Measure* first, const std::vector<staff_idx_t>& staves, const Fraction& sig)
{
    if (first->isMMRest()) {
        first = first->mmRestFirst();
    }
    const Fraction tick = first->tick();
    MasterScore* master = score->masterScore();
    const Measures before = polymetricMeasures(master, tick);

    std::map<const Staff*, std::set<Fraction> > barlinesBefore;
    for (const Staff* staff : master->staves()) {
        barlinesBefore[staff] = barlineTicks(staff, tick);
    }

    std::set<Staff*> done;
    for (staff_idx_t idx : staves) {
        if (Staff* staff = score->staff(idx)) {
            for (Staff* linked : staff->staffList()) {
                if (done.insert(linked).second) {
                    setSig(linked, tick, sig);
                }
            }
        }
    }

    arrange(master, tick, before);

    // Where there is no barline any more, what it had divided is one note again
    for (const auto& [staff, barlines] : barlinesBefore) {
        joinAtFormerBarlines(master, staff, tick, barlines);
    }
}

// ---------------------------------------------------------------------------------------------------------------------

static bool canBeJoined(const Measure* m)
{
    const Fraction bars = m->ticks() / m->timesig();
    if (m->isMMRest() || bars.reduced().denominator() != 1) {
        return false;
    }
    for (const EngravingItem* e : m->el()) {
        if (e->isMarker() || e->isJump()) {
            return false;
        }
    }
    for (staff_idx_t i = 0; i < m->score()->nstaves(); ++i) {
        if (m->isMeasureRepeatGroup(i)) {
            return false;
        }
    }
    return true;
}

static bool canBeJoined(const Measure* a, const Measure* b)
{
    if (a->next() != b || !canBeJoined(a) || !canBeJoined(b) || !a->timesig().identical(b->timesig())) {
        return false;
    }
    if (a->lineBreak() || a->pageBreak() || a->sectionBreak() || a->repeatEnd() || b->repeatStart()) {
        return false;
    }
    const SystemLocks* locks = a->score()->systemLocks();
    if (locks->lockContaining(a) != locks->lockContaining(b)) {
        return false;
    }
    if (const Segment* s = b->findSegmentR(SegmentType::TimeSig, Fraction(0, 1))) {
        for (const EngravingItem* e : s->elist()) {
            if (e && !e->generated()) {
                return false;
            }
        }
    }
    return true;
}

//! The same music in measures of other lengths, in place of those from first to last
static bool changeLengths(MasterScore* master, Measure* first, Measure* last, const std::vector<Fraction>& lengths)
{
    const Fraction tick = first->tick();
    const Fraction endTick = last->endTick();

    if (!last->nextMeasure()) {
        last->getSegment(SegmentType::EndBarLine, endTick); // a new measure has nothing after its notes, which would be left out
    }

    ScoreRange range;
    range.read(first->first(), last->nextMeasure() ? last->nextMeasure()->first() : last->last());

    for (Score* score : master->scoreList()) {
        Measure* m1 = score->tick2measure(tick);
        Measure* m2 = score->tick2measure(endTick - Fraction::eps());
        if (m1->isMMRest()) {
            m1 = m1->mmRestFirst();
        }
        if (m2->isMMRest()) {
            m2 = m2->mmRestLast();
        }

        for (const auto& i : score->spannerMap().findOverlapping(tick.ticks(), endTick.ticks())) {
            if (i.value->tick() >= tick && i.value->tick() < endTick) {
                score->doUndoRemoveElement(i.value);
            }
        }

        const SystemLock* lock = score->systemLocks()->lockContaining(m1);
        MeasureBase* lockStart = lock ? lock->startMB() : nullptr;
        MeasureBase* lockEnd = lock ? lock->endMB() : nullptr;
        if (lock) {
            EditSystemLocks::undoRemoveSystemLock(score, lock);
        }

        Measure* newFirst = nullptr;
        Measure* newLast = nullptr;
        Fraction t = tick;
        for (const Fraction& length : lengths) {
            Measure* m = Factory::createMeasure(score->dummy()->system());
            m->setTimesig(m1->timesig());
            m->setTicks(length);
            m->setTick(t);
            t += length;
            m->setPrev(newLast);
            if (newLast) {
                newLast->setNext(m);
            } else {
                newFirst = m;
            }
            newLast = m;
        }

        // What the measures at the ends say about the system and the page
        newFirst->setNoOffset(m1->noOffset());
        newFirst->setMeasureNumberMode(m1->measureNumberMode());
        newFirst->setRepeatStart(m1->repeatStart());
        newFirst->setFreeBlockPos(m1->freeBlockPos());
        newFirst->setFreeBlockWidth(m1->freeBlockWidth());
        newFirst->setFreeBlockParts(m1->freeBlockParts());
        newFirst->setFreeBlockTime(m1->freeBlockTime());
        newFirst->setFreeBlockGroup(m1->freeBlockGroup());
        newFirst->setInstrumentNameOffsets(m1->instrumentNameOffsets());
        newLast->setRepeatEnd(m2->repeatEnd());
        newLast->setRepeatCount(m2->repeatCount());
        for (const EngravingItem* e : m2->el()) {
            if (e->isLayoutBreak()) {
                LayoutBreak* layoutBreak = Factory::copyLayoutBreak(*toLayoutBreak(e));
                layoutBreak->setParent(newLast);
                newLast->add(layoutBreak);
            }
        }

        score->undoRemoveMeasures(m1, m2, true);
        newFirst->setPrev(m1->prev());
        newLast->setNext(m2->next());
        score->undo(new InsertMeasures(newFirst, newLast));

        if (lockStart) {
            EditSystemLocks::undoAddSystemLock(score, new SystemLock(lockStart == m1 ? newFirst : lockStart,
                                                                     lockEnd == m2 ? newLast : lockEnd));
        }
    }

    if (!range.write(master, tick)) {
        return false;
    }
    for (Score* score : master->scoreList()) {
        score->connectTies(true);
    }
    return true;
}

void EditMeters::arrange(MasterScore* score, const Fraction& tick, const Measures& before)
{
    std::vector<std::pair<Measure*, Measure*> > runs;
    Measure* previous = nullptr;
    for (Measure* m = score->tick2measure(tick); m; m = m->nextMeasure()) {
        if (!m->isPolymetric() && before.count(m) == 0) {
            previous = nullptr;
            continue;
        }
        if (previous && canBeJoined(previous, m)) {
            runs.back().second = m;
        } else {
            runs.push_back({ m, m });
        }
        previous = m;
    }

    score->deselectAll();
    for (auto [first, last] : runs) {
        if (!canBeJoined(first)) {
            continue;
        }
        const Fraction length = first->timesig() * measuresToJoin(first);
        std::vector<Fraction> lengths;
        for (Fraction left = last->endTick() - first->tick(); left > Fraction(0, 1); left -= lengths.back()) {
            lengths.push_back(std::min(left, length));
        }

        bool isSame = true;
        size_t i = 0;
        for (const Measure* m = first; m && isSame; m = m == last ? nullptr : m->nextMeasure()) {
            isSame = i < lengths.size() && m->ticks() == lengths.at(i++);
        }
        if ((!isSame || i != lengths.size()) && !changeLengths(score, first, last, lengths)) {
            return; // the error is set: the command is not done
        }
    }
}

// ---------------------------------------------------------------------------------------------------------------------

//! What to write from tick for this length, that can go over barlines
struct MeterPiece {
    Fraction tick;
    Fraction ticks;
    TDuration duration;
};

static std::vector<MeterPiece> pieces(const Staff* staff, const Measure* measure, Fraction tick, const Fraction& endTick, bool isRest)
{
    std::vector<MeterPiece> result;
    while (tick < endTick) {
        const Staff::MeterBar bar = staff->meterBar(measure, tick);
        const Fraction end = std::min(bar.end, endTick);
        if (isRest && tick == bar.start && end == bar.end) {
            result.push_back({ tick, end - tick, TDuration(DurationType::V_MEASURE) });
        } else {
            Fraction t = tick;
            for (const TDuration& d : EditMeters::durations(staff, measure, tick, end - tick, isRest, isRest ? 0 : 3)) {
                result.push_back({ t, d.fraction(), d });
                t += d.fraction();
            }
        }
        tick = end;
    }
    return result;
}

static void addTie(Score* score, Note* note, Note* endNote)
{
    Tie* tie = Factory::createTie(score->dummy());
    tie->setStartNote(note);
    tie->setEndNote(endNote);
    tie->setTick(note->tick());
    tie->setTick2(endNote->tick());
    tie->setTrack(note->track());
    score->undoAddElement(tie);
}

static void rewrite(Score* score, Measure* measure, ChordRest* cr, const std::vector<MeterPiece>& parts);

static void splitAtBarlines(Score* score, const Staff* staff, Measure* measure, ChordRest* cr)
{
    if (cr->isMeasureRepeat() || cr->isMMRest() || cr->tuplet()) {
        return;
    }
    const Fraction tick = cr->tick();
    const Fraction endTick = tick + cr->ticks();
    const Staff::MeterBar bar = staff->meterBar(measure, tick);
    const bool isMeasureRest = cr->isRest() && cr->durationType().isMeasure();
    const bool isWrongRest = isMeasureRest && (tick != bar.start || endTick != bar.end);
    if ((endTick <= bar.end && !isWrongRest) || endTick > measure->endTick()) {
        return;
    }

    rewrite(score, measure, cr, pieces(staff, measure, tick, endTick, cr->isRest()));
}

//! The same note or rest, in these parts: the notes are tied
static void rewrite(Score* score, Measure* measure, ChordRest* cr, const std::vector<MeterPiece>& parts)
{
    if (parts.empty()) {
        return;
    }

    if (cr->isChord() && toChord(cr)->tremoloTwoChord()) {
        score->undoRemoveElement(toChord(cr)->tremoloTwoChord());
    }

    const track_idx_t track = cr->track();
    // The ties that go on from here belong to the last part
    std::vector<Tie*> ties;
    if (cr->isChord()) {
        for (Note* note : toChord(cr)->notes()) {
            Tie* tie = note->tieForNonPartial();
            ties.push_back(tie);
            if (tie) {
                score->undoRemoveElement(tie);
            }
        }
    }

    cr->undoChangeProperty(Pid::DURATION, parts.front().ticks);
    cr->undoChangeProperty(Pid::DURATION_TYPE_WITH_DOTS, parts.front().duration.typeWithDots());

    Chord* chord = cr->isChord() ? toChord(cr) : nullptr;
    for (size_t i = 1; i < parts.size(); ++i) {
        const MeterPiece& part = parts.at(i);
        if (chord) {
            chord = score->addChord(part.tick, part.duration, chord, true, nullptr);
            continue;
        }
        Rest* rest = Factory::createRest(score->dummy()->segment(), part.duration);
        rest->setTicks(part.ticks);
        rest->setTrack(track);
        score->undoAddCR(rest, measure, part.tick);
        rest->setGap(toRest(cr)->isGap());
    }

    for (size_t i = 0; chord && i < ties.size() && i < chord->notes().size(); ++i) {
        if (ties.at(i) && ties.at(i)->endNote()) {
            addTie(score, chord->notes().at(i), ties.at(i)->endNote());
        }
    }
}

//! The second goes on from the first: rests, or notes that are all tied
static bool isContinuation(const ChordRest* first, const ChordRest* second)
{
    if (first->tick() + first->ticks() != second->tick() || first->tuplet() || second->tuplet()
        || first->isRest() != second->isRest() || first->staffMove() != second->staffMove()) {
        return false;
    }
    if (second->segment()->findAnnotation(ElementType::FERMATA, second->track(), second->track())) {
        return false;
    }
    if (first->isRest()) {
        return !first->isMeasureRepeat() && !second->isMeasureRepeat() && !first->isMMRest() && !second->isMMRest()
               && toRest(first)->isGap() == toRest(second)->isGap();
    }

    const Chord* a = toChord(first);
    const Chord* b = toChord(second);
    if (a->notes().size() != b->notes().size() || !b->articulations().empty() || !b->graceNotes().empty() || b->arpeggio()
        || a->tremoloTwoChord() || b->tremoloTwoChord() || a->tremoloSingleChord() || b->tremoloSingleChord()) {
        return false;
    }
    for (size_t i = 0; i < a->notes().size(); ++i) {
        const Tie* tie = a->notes().at(i)->tieForNonPartial();
        if (!tie || tie->endNote() != b->notes().at(i)) {
            return false;
        }
    }
    return true;
}

static void joinAtFormerBarlines(MasterScore* score, const Staff* staff, const Fraction& from, const std::set<Fraction>& barlines)
{
    const std::set<Fraction> barlinesNow = barlineTicks(staff, from);
    std::set<Fraction> former;
    std::set_difference(barlines.begin(), barlines.end(), barlinesNow.begin(), barlinesNow.end(), std::inserter(former, former.end()));
    if (former.empty()) {
        return;
    }

    for (Measure* m = score->tick2measure(from); m; m = m->nextMeasure()) {
        for (voice_idx_t voice = 0; voice < VOICES; ++voice) {
            const track_idx_t track = staff->idx() * VOICES + voice;
            std::vector<std::vector<ChordRest*> > runs;
            for (Segment* s = m->first(SegmentType::ChordRest); s; s = s->next(SegmentType::ChordRest)) {
                ChordRest* cr = s->cr(track);
                if (!cr) {
                    continue;
                }
                // Up to the barlines that there are now
                if (!runs.empty() && barlinesNow.count(cr->tick()) == 0 && isContinuation(runs.back().back(), cr)) {
                    runs.back().push_back(cr);
                } else {
                    runs.push_back({ cr });
                }
            }

            for (const std::vector<ChordRest*>& run : runs) {
                const bool isDivided = std::any_of(run.begin() + 1, run.end(), [&](const ChordRest* cr) {
                    return former.count(cr->tick()) > 0;
                });
                if (!isDivided) {
                    continue;
                }
                ChordRest* first = run.front();
                const Fraction endTick = run.back()->tick() + run.back()->ticks();
                const std::vector<MeterPiece> parts = pieces(staff, m, first->tick(), endTick, first->isRest());

                // The ties after the last one start from the first, until it is written again
                std::vector<Note*> next;
                if (first->isChord()) {
                    for (Note* note : toChord(run.back())->notes()) {
                        const Tie* tie = note->tieForNonPartial();
                        next.push_back(tie ? tie->endNote() : nullptr);
                    }
                    for (ChordRest* cr : run) {
                        for (Note* note : toChord(cr)->notes()) {
                            if (Tie* tie = note->tieForNonPartial()) {
                                score->undoRemoveElement(tie);
                            }
                        }
                    }
                }
                for (size_t i = 1; i < run.size(); ++i) {
                    score->undoRemoveElement(run.at(i));
                }
                for (size_t i = 0; i < next.size(); ++i) {
                    if (next.at(i)) {
                        addTie(score, toChord(first)->notes().at(i), next.at(i));
                    }
                }
                rewrite(score, m, first, parts);
            }
        }
    }
}

void EditMeters::splitAtBarlines(MasterScore* score)
{
    for (Measure* m = score->firstMeasure(); m; m = m->nextMeasure()) {
        if (!m->isPolymetric()) {
            continue;
        }
        for (staff_idx_t idx : score->uniqueStaves()) {
            std::vector<ChordRest*> list;
            for (Segment* s = m->first(SegmentType::ChordRest); s; s = s->next(SegmentType::ChordRest)) {
                for (voice_idx_t voice = 0; voice < VOICES; ++voice) {
                    if (ChordRest* cr = s->cr(idx * VOICES + voice)) {
                        list.push_back(cr);
                    }
                }
            }
            for (ChordRest* cr : list) {
                ::splitAtBarlines(score, score->staff(idx), m, cr);
            }
        }
    }
}
