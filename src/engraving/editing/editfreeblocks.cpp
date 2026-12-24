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

#include "editsystemlocks.h"

#include "../dom/masterscore.h"
#include "../dom/measure.h"
#include "../dom/measurebase.h"
#include "../dom/mscore.h"
#include "../dom/page.h"
#include "../dom/score.h"
#include "../dom/system.h"
#include "../dom/systemlock.h"

using namespace mu::engraving;

static MeasureBase* dataMeasure(MeasureBase* mb)
{
    return const_cast<MeasureBase*>(mb->freeBlockDataMeasure());
}

static void setBlock(MeasureBase* first, const PointF& pos, double width)
{
    MeasureBase* mb = dataMeasure(first);
    mb->undoChangeProperty(Pid::FREE_BLOCK_POS, pos);
    mb->undoChangeProperty(Pid::FREE_BLOCK_WIDTH, width);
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
    if (!system->isLocked()) {
        EditSystemLocks::undoAddSystemLock(score, new SystemLock(system->first(), system->last()));
    }
    setBlock(system->first(), pos, width);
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

Measure* EditFreeBlocks::addBlock(Score* score, const PointF& pos, double width, int measuresCount)
{
    measuresCount = std::max(measuresCount, 1);

    if (!score->pages().empty()) {
        freezePage(score, score->pages().back());
    }

    // The page was empty: use the measure that was off the page
    Measure* first = nullptr;
    for (const System* system : score->systems()) {
        if (isOffPage(system) && system->last() == score->last()) {
            first = system->firstMeasure();
            measuresCount -= int(system->measures().size());
            break;
        }
    }

    const MeasureBase* lastBefore = score->last();
    if (measuresCount > 0) {
        score->appendMeasures(measuresCount);
    }

    if (!first) {
        MeasureBase* mb = lastBefore ? lastBefore->next() : score->first();
        first = mb && mb->isMeasure() ? toMeasure(mb) : nullptr;
    }
    IF_ASSERT_FAILED(first && score->last()) {
        return nullptr;
    }

    EditSystemLocks::makeIntoSystem(score, first, score->last());
    setBlock(first, pos, std::max(width, MIN_WIDTH));

    return first;
}

void EditFreeBlocks::removeBlock(Score* score, const System* system)
{
    Measure* first = system->firstMeasure();
    Measure* last = system->lastMeasure();
    if (!first || !last) {
        return;
    }

    if (first->isMMRest()) {
        first = first->mmRestFirst();
    }
    if (last->isMMRest()) {
        last = last->mmRestLast();
    }

    const bool isWholeScore = first == score->firstMeasure() && last == score->lastMeasure();
    if (!isWholeScore) {
        score->deleteMeasures(first, last);
        return;
    }

    score->deselectAll();
    score->select(first, SelectType::RANGE, 0);
    score->select(last, SelectType::RANGE, score->nstaves() - 1);
    score->cmdDeleteSelection();
    score->deselectAll();

    if (first != last) {
        score->deleteMeasures(first->nextMeasure(), last);
    }

    if (!first->isStartOfSystemLock()) {
        EditSystemLocks::undoAddSystemLock(score, new SystemLock(first, first));
    }
    setBlock(first, offPagePos(), 100.0);
}

void EditFreeBlocks::onMeasureInserted(Score* score, Measure* measure)
{
    // In the middle of a block: already in its lock
    if (score->systemLocks()->lockContaining(measure)) {
        return;
    }

    // Before the first measure of a block: this is the first now
    MeasureBase* next = measure->next();
    if (next && next->isStartOfFreeBlock()) {
        const PointF pos = next->freeBlockPos();
        const double width = next->freeBlockWidth();
        MeasureBase* last = next->systemLock()->endMB();
        setBlock(next, PointF(), 0.0);
        EditSystemLocks::makeIntoSystem(score, measure, last);
        setBlock(measure, pos, width);
        return;
    }

    // At the end of the score: goes on with the last block
    MeasureBase* prev = measure->prev();
    const SystemLock* lock = !next && prev ? score->systemLocks()->lockContaining(prev) : nullptr;
    if (lock && lock->startMB()->isStartOfFreeBlock()) {
        EditSystemLocks::makeIntoSystem(score, lock->startMB(), measure);
    }
}

void EditFreeBlocks::onRemoveMeasures(Score* score, MeasureBase* first, MeasureBase* last)
{
    // The measure that now begins the block takes its place
    const SystemLock* lastLock = score->systemLocks()->lockContaining(last);
    if (lastLock && lastLock->endMB() != last && lastLock->startMB()->isStartOfFreeBlock()
        && lastLock->startMB()->isAfterOrEqual(first)) {
        if (MeasureBase* newStart = last->nextMeasure()) {
            setBlock(newStart, lastLock->startMB()->freeBlockPos(), lastLock->startMB()->freeBlockWidth());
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
