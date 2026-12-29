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

#include "editfreeblocks.h"

#include <algorithm>

#include "editmeters.h"
#include "editsystemlocks.h"
#include "undo.h"

#include "../dom/masterscore.h"
#include "../dom/measure.h"
#include "../dom/measurebase.h"
#include "../dom/mscore.h"
#include "../dom/page.h"
#include "../dom/pageobject.h"
#include "../dom/part.h"
#include "../dom/score.h"
#include "../dom/staff.h"
#include "../dom/system.h"
#include "../dom/systemlock.h"

#include "../rw/xmlreader.h"

using namespace mu::engraving;

static MeasureBase* dataMeasure(MeasureBase* mb)
{
    return const_cast<MeasureBase*>(mb->freeBlockDataMeasure());
}

static FreeBlock blockOf(const MeasureBase* first)
{
    const MeasureBase* mb = first->freeBlockDataMeasure();
    return { mb->freeBlockPos(), mb->freeBlockWidth(), mb->freeBlockParts(), mb->freeBlockTime(),
             mb->freeBlockGroup(), mb->instrumentNameOffsets() };
}

static void setBlock(MeasureBase* first, const FreeBlock& block)
{
    MeasureBase* mb = dataMeasure(first);
    mb->undoChangeProperty(Pid::FREE_BLOCK_POS, block.pos);
    mb->undoChangeProperty(Pid::FREE_BLOCK_WIDTH, block.width);
    mb->undoChangeProperty(Pid::FREE_BLOCK_PARTS, block.parts);
    mb->undoChangeProperty(Pid::FREE_BLOCK_TIME, block.freeTime);
    mb->undoChangeProperty(Pid::FREE_BLOCK_GROUP, block.group);
    mb->undoChangeProperty(Pid::INSTRUMENT_NAME_OFFSETS, block.nameOffsets);
}

static void setPageBreak(MeasureBase* mb, bool v)
{
    if (mb->isMeasure() && toMeasure(mb)->isMMRest()) {
        mb = toMeasure(mb)->mmRestLast();
    }
    mb->undoSetPageBreak(v);
}

static void makeFree(Score* score, const System* system, const PointF& pos, double width)
{
    FreeBlock block = ::blockOf(system->first());
    block.pos = pos;
    block.width = width;

    if (!system->isLocked()) {
        EditSystemLocks::undoAddSystemLock(score, new SystemLock(system->first(), system->last()));
    }
    setBlock(system->first(), block);
}

//! Like in a slide, moving one object leaves the others alone: the systems of the page stay where they are, and on this page
static void freezePage(Score* score, const Page* page)
{
    if (!page || page->systems().empty()) {
        return;
    }

    for (const System* system : page->systems()) {
        if (!system->isFreeBlock() && system->first()->isMeasure()) {
            makeFree(score, system, system->pos() / DPMM, std::max(system->width() / DPMM, EditFreeBlocks::MIN_WIDTH));
        }
    }

    // Free blocks take no space, so only a page break keeps them on their page
    const MeasureBase* first = page->systems().front()->first();
    const MeasureBase* last = page->systems().back()->last();
    if (MeasureBase* before = first->prevMM()) {
        setPageBreak(before, true);
    }
    if (last->nextMM()) {
        setPageBreak(const_cast<MeasureBase*>(last), true);
    }
}

PointF EditFreeBlocks::offPagePos()
{
    return PointF(-10000.0, -10000.0);
}

bool EditFreeBlocks::isOffPage(const System* system)
{
    return system->isFreeBlock() && system->first()->freeBlockDataMeasure()->freeBlockPos().x() <= offPagePos().x() * 0.5;
}

void EditFreeBlocks::placeBlock(Score* score, const System* system, const PointF& pos, double width)
{
    if (!system->first()->isMeasure()) {
        return; // frames have their own place
    }

    freezePage(score, system->page());
    makeFree(score, system, pos, std::max(width, MIN_WIDTH));
}

//! Empty measures at the end of the page, with the page break after them if there was one
static std::pair<Measure*, Measure*> addMeasuresToPage(Score* score, const Page* page, int count)
{
    MeasureBase* after = page->systems().back()->last();
    if (after->isMeasure() && toMeasure(after)->isMMRest()) {
        after = toMeasure(after)->mmRestLast();
    }
    MeasureBase* before = after->next();

    Score::InsertMeasureOptions options;
    options.moveSignaturesClef = false;
    options.joinFreeBlocks = false;
    for (int i = 0; i < count; ++i) {
        score->insertMeasure(ElementType::MEASURE, before, options);
    }

    Measure* first = after->nextMeasure();
    Measure* last = before ? before->prevMeasure() : score->lastMeasure();
    if (before) {
        setPageBreak(after, false);
        setPageBreak(last, true);
    }
    return { first, last };
}

static Measure* addBlockWithMeasures(Score* score, const Page* page, const FreeBlock& block, int measuresCount)
{
    if (!page || page->systems().empty()) {
        return nullptr;
    }

    measuresCount = std::max(measuresCount, 1);
    freezePage(score, page);

    // Without measures: one long measure, or the notes over a (hidden) barline would be split and tied
    const int realCount = block.freeTime ? 1 : measuresCount;

    Measure* first = nullptr;
    Measure* last = nullptr;

    // The page was empty: use the measure that was off the page
    for (const System* system : page->systems()) {
        if (EditFreeBlocks::isOffPage(system)) {
            first = system->firstMeasure();
            last = system->lastMeasure();
        }
    }

    if (!first) {
        std::tie(first, last) = addMeasuresToPage(score, page, realCount);
    } else if (realCount > 1) {
        last = addMeasuresToPage(score, page, realCount - 1).second;
    }
    IF_ASSERT_FAILED(first && last) {
        return nullptr;
    }

    if (block.freeTime && measuresCount > 1) {
        first->adjustToLen(first->timesig() * measuresCount);
    }

    EditSystemLocks::makeIntoSystem(score, first, last);
    FreeBlock newBlock = block;
    newBlock.width = std::max(block.width, EditFreeBlocks::MIN_WIDTH);
    setBlock(first, newBlock);

    return first;
}

static void addMeasuresAfter(Score* score, Measure* last, int count)
{
    Score::InsertMeasureOptions options;
    options.moveSignaturesClef = false;
    options.joinPreviousBlock = true;
    MeasureBase* before = last->next();
    for (int i = 0; i < count; ++i) {
        score->insertMeasure(ElementType::MEASURE, before, options);
    }
}

//! With different meters: up to where all the barlines meet, or some staves would end in the middle of a measure
static void completeMeters(Score* score, Measure* first, Measure* last)
{
    if (!first->isPolymetric()) {
        return;
    }
    const Fraction measures = ((last->endTick() - first->tick()) / first->timesig()).reduced();
    const int meeting = EditMeters::measuresToMeeting(first);
    if (measures.denominator() == 1 && measures.numerator() % meeting != 0) {
        addMeasuresAfter(score, last, meeting - measures.numerator() % meeting);
    }
}

Measure* EditFreeBlocks::addBlock(Score* score, const Page* page, const FreeBlock& block, int measuresCount)
{
    Measure* first = addBlockWithMeasures(score, page, block, measuresCount);
    if (!first || !first->isPolymetric()) {
        return first;
    }
    const Fraction tick = first->tick();
    completeMeters(score, first, toMeasure(first->systemLock()->endMB()));
    EditMeters::arrange(score->masterScore(), tick);
    return score->tick2measure(tick);
}

static std::pair<Measure*, Measure*> measuresOf(const System* system)
{
    Measure* first = system->firstMeasure();
    Measure* last = system->lastMeasure();
    if (first && first->isMMRest()) {
        first = first->mmRestFirst();
    }
    if (last && last->isMMRest()) {
        last = last->mmRestLast();
    }
    return { first, last };
}

static void selectMeasures(Score* score, Measure* first, Measure* last)
{
    score->deselectAll();
    Segment* endSegment = last == score->lastMeasure() ? nullptr : last->last();
    score->selection().setRange(first->first(SegmentType::ChordRest), endSegment, 0, score->nstaves());
    score->selection().updateSelectedElements();
}

void EditFreeBlocks::removeBlock(Score* score, const System* system)
{
    auto [first, last] = measuresOf(system);
    if (!first || !last) {
        return;
    }

    const Page* page = system->page();
    freezePage(score, page);

    size_t blocksOfPage = 0;
    for (const System* s : page->systems()) {
        blocksOfPage += s->firstMeasure() ? 1 : 0;
    }
    if (blocksOfPage > 1) {
        score->deleteMeasures(first, last);
        return;
    }

    // The page stays, blank: its measure goes off the page
    selectMeasures(score, first, last);
    score->cmdDeleteSelection();
    score->deselectAll();

    if (first != last) {
        score->deleteMeasures(first->nextMeasure(), last);
    }

    if (!first->isStartOfSystemLock()) {
        EditSystemLocks::undoAddSystemLock(score, new SystemLock(first, first));
    }
    setBlock(first, { offPagePos(), 100.0, String(), false, 0, String() });
}

FreeBlock EditFreeBlocks::blockOf(const System* system)
{
    return ::blockOf(system->first());
}

FreeBlockCopy EditFreeBlocks::copyBlock(Score* score, const System* system)
{
    FreeBlockCopy copy;
    auto [first, last] = measuresOf(system);
    if (!first || !last) {
        return copy;
    }

    copy.block = ::blockOf(system->first());
    if (!system->isFreeBlock()) {
        copy.block.pos = system->pos() / DPMM;
        copy.block.width = std::max(system->width() / DPMM, MIN_WIDTH);
    }
    for (const Measure* m = first; m; m = m->nextMeasure()) {
        copy.lengths.push_back(m->ticks());
        if (m == last) {
            break;
        }
    }

    // Everything in the block, whatever the user filters in the selection
    const SelectionFilter filter = score->selectionFilter();
    score->selectionFilter() = SelectionFilter();
    selectMeasures(score, first, last);
    copy.music = score->selection().mimeData();
    score->deselectAll();
    score->selectionFilter() = filter;
    return copy;
}

Measure* EditFreeBlocks::pasteBlock(Score* score, const Page* page, const FreeBlockCopy& copy)
{
    if (copy.lengths.empty()) {
        return nullptr;
    }

    FreeBlock block = copy.block;
    StringList parts; // it can come from another score
    for (const String& id : block.parts.split(u',')) {
        for (const Part* part : score->parts()) {
            if (String::number(size_t(part->id().toUint64())) == id) {
                parts << id;
            }
        }
    }
    block.parts = parts.join(u",");

    FreeBlock newBlock = block;
    newBlock.freeTime = false; // the lengths are set here
    Measure* first = addBlockWithMeasures(score, page, newBlock, int(copy.lengths.size()));
    if (!first) {
        return nullptr;
    }

    Measure* m = first;
    for (const Fraction& length : copy.lengths) {
        if (m->ticks() != length) {
            m->adjustToLen(length);
        }
        m = m->nextMeasure();
    }
    setBlock(first, block);

    const SelectionFilter filter = score->selectionFilter();
    score->selectionFilter() = SelectionFilter();
    Segment* segment = first->first(SegmentType::ChordRest);
    if (segment && !copy.music.empty()) {
        XmlReader xml(copy.music);
        score->pasteStaff(xml, segment, 0);
        score->selection().updateSelectedElements(); // the paste leaves a range to select later: not in the next edit
    }
    score->deselectAll();
    score->selectionFilter() = filter;
    return first;
}

Measure* EditFreeBlocks::moveToPage(Score* score, const System* system, const Page* page, const PointF& pos)
{
    if (!page || !system->firstMeasure() || page == system->page()) {
        return nullptr;
    }

    freezePage(score, system->page());
    freezePage(score, page);

    FreeBlockCopy copy = copyBlock(score, system);
    copy.block.pos = pos;
    Measure* first = pasteBlock(score, page, copy);
    if (first) {
        removeBlock(score, system);
    }
    return first;
}

Measure* EditFreeBlocks::duplicateBlock(Score* score, const System* system, const PointF& pos)
{
    if (!system->firstMeasure()) {
        return nullptr;
    }

    freezePage(score, system->page());
    FreeBlockCopy copy = copyBlock(score, system);
    copy.block.pos = pos;
    return pasteBlock(score, system->page(), copy);
}

void EditFreeBlocks::setGroup(Score* score, const System* system, int group)
{
    freezePage(score, system->page());
    FreeBlock block = ::blockOf(system->first());
    block.group = group;
    setBlock(system->first(), block);
}

void EditFreeBlocks::setParts(Score* score, const System* system, const String& parts)
{
    freezePage(score, system->page());
    FreeBlock block = ::blockOf(system->first());
    block.parts = parts;
    setBlock(system->first(), block);
}

void EditFreeBlocks::setFreeTime(Score* score, const System* system, bool freeTime)
{
    freezePage(score, system->page());
    FreeBlock block = ::blockOf(system->first());
    block.freeTime = freeTime;
    setBlock(system->first(), block);
}

Measure* EditFreeBlocks::addPage(Score* score, const Page* page)
{
    if (!page || page->systems().empty()) {
        return nullptr;
    }

    const int pageIndex = int(score->pageIdx(page));
    freezePage(score, page);

    MeasureBase* lastOfPage = page->systems().back()->last();
    Measure* first = addMeasuresToPage(score, page, 1).first;
    IF_ASSERT_FAILED(first) {
        return nullptr;
    }
    setPageBreak(lastOfPage, true);
    EditSystemLocks::undoAddSystemLock(score, new SystemLock(first, first));
    setBlock(first, { offPagePos(), 100.0, String(), false, 0 });

    // The objects of the next pages go with them
    std::vector<PageObject> objects = score->pageObjects();
    for (PageObject& object : objects) {
        object.page += object.page > pageIndex ? 1 : 0;
    }
    setPageObjects(score, objects);

    return first;
}

void EditFreeBlocks::removePage(Score* score, const Page* page)
{
    if (!page || score->pages().size() < 2) {
        return;
    }

    const int pageIndex = int(score->pageIdx(page));
    freezePage(score, page);

    MeasureBase* first = page->systems().front()->first();
    MeasureBase* last = page->systems().back()->last();
    if (first->isMeasure() && toMeasure(first)->isMMRest()) {
        first = toMeasure(first)->mmRestFirst();
    }
    score->deleteMeasures(first, last);

    std::vector<PageObject> objects;
    for (PageObject object : score->pageObjects()) {
        if (object.page != pageIndex) {
            object.page -= object.page > pageIndex ? 1 : 0;
            objects.push_back(object);
        }
    }
    setPageObjects(score, objects);
}

//---------------------------------------------------------
//   ChangePageObjects
//---------------------------------------------------------

class ChangePageObjects : public UndoCommand
{
    OBJECT_ALLOCATOR(engraving, ChangePageObjects)

    Score* m_score = nullptr;
    std::vector<PageObject> m_objects;

    void flip(EditData*) override
    {
        std::vector<PageObject> old = m_score->pageObjects();
        m_score->setPageObjects(m_objects);
        m_objects = std::move(old);
    }

public:
    ChangePageObjects(Score* score, const std::vector<PageObject>& objects)
        : m_score(score), m_objects(objects) {}

    UNDO_NAME("ChangePageObjects")
};

void EditFreeBlocks::setPageObjects(Score* score, const std::vector<PageObject>& objects)
{
    score->undo(new ChangePageObjects(score, objects));
}

void EditFreeBlocks::onMeasureInserted(Score* score, Measure* measure, bool joinPrevious)
{
    // In the middle of a block: already in its lock
    if (score->systemLocks()->lockContaining(measure)) {
        return;
    }

    MeasureBase* next = measure->next();
    MeasureBase* prev = measure->prev();
    const SystemLock* lock = prev ? score->systemLocks()->lockContaining(prev) : nullptr;
    const bool isAfterBlock = lock && lock->startMB()->isStartOfFreeBlock();

    // At the end of a block, or of the score: goes on with that block
    if (isAfterBlock && (joinPrevious || !next)) {
        const bool pageBreak = prev->pageBreak();
        if (pageBreak) {
            setPageBreak(prev, false);
        }
        EditSystemLocks::makeIntoSystem(score, lock->startMB(), measure);
        if (pageBreak && next) {
            setPageBreak(measure, true);
        }
        return;
    }

    // Before the first measure of a block: this is the first now
    if (next && next->isStartOfFreeBlock()) {
        const FreeBlock block = ::blockOf(next);
        MeasureBase* last = next->systemLock()->endMB();
        setBlock(next, FreeBlock());
        EditSystemLocks::makeIntoSystem(score, measure, last);
        setBlock(measure, block);
    }
}

void EditFreeBlocks::addMeasures(Score* score, const System* system, int count)
{
    auto [first, last] = measuresOf(system);
    if (!first || !last || count < 1) {
        return;
    }
    if (::blockOf(system->first()).freeTime) { // the same measure, longer: see addBlock
        last->adjustToLen(last->ticks() + last->timesig() * count);
        return;
    }
    freezePage(score, system->page());
    const Fraction tick = first->tick();
    addMeasuresAfter(score, last, count);
    EditMeters::arrange(score->masterScore(), tick);
}

void EditFreeBlocks::setMeter(Score* score, const System* system, const std::vector<staff_idx_t>& staves, const Fraction& sig)
{
    auto [first, last] = measuresOf(system);
    if (!first || !last) {
        return;
    }
    const Fraction tick = first->tick();
    const Fraction lastTick = last->tick();
    const bool isBlock = system->isFreeBlock();
    EditMeters::setMeter(score, first, staves, sig);

    // Is there music that would have to wait for the new measures?
    first = score->tick2measure(tick);
    last = isBlock ? score->tick2measure(lastTick) : score->lastMeasure();
    bool isEmpty = true;
    for (const Measure* m = first; m && isBlock; m = m == last ? nullptr : m->nextMeasure()) {
        for (const Segment* s = m->first(SegmentType::ChordRest); s; s = s->next(SegmentType::ChordRest)) {
            for (const EngravingItem* e : s->elist()) {
                isEmpty &= !e || !e->isChord();
            }
        }
    }
    if (first && last && (isEmpty || !last->nextMeasure()) && first->timesig().identical(last->timesig())) {
        completeMeters(score, first, last);
        EditMeters::arrange(score->masterScore(), tick);
    }
}

void EditFreeBlocks::onRemoveMeasures(Score* score, MeasureBase* first, MeasureBase* last)
{
    // The measure that now begins the block takes its place
    const SystemLock* lastLock = score->systemLocks()->lockContaining(last);
    if (lastLock && lastLock->endMB() != last && lastLock->startMB()->isStartOfFreeBlock()
        && lastLock->startMB()->isAfterOrEqual(first)) {
        if (MeasureBase* newStart = last->nextMeasure()) {
            setBlock(newStart, ::blockOf(lastLock->startMB()));
        }
    }

    // The page break goes with the last measure of a page: the other blocks of the page need it (see freezePage)
    MeasureBase* before = first->prevMeasure();
    const SystemLock* beforeLock = before ? score->systemLocks()->lockContaining(before) : nullptr;
    if (!beforeLock || !beforeLock->startMB()->isStartOfFreeBlock()) {
        return;
    }

    if (!last->nextMeasure()) {
        setPageBreak(before, false); // no page after this one
        return;
    }

    for (const MeasureBase* mb = first; mb; mb = mb->next()) {
        if (mb->pageBreak()) {
            setPageBreak(before, true);
            return;
        }
        if (mb == last) {
            break;
        }
    }
}
