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

#pragma once

#include <vector>

#include "global/types/bytearray.h"

#include "../types/types.h"

namespace mu::engraving {
class Measure;
class MeasureBase;
class Page;
class Score;
class System;
struct PageObject;

struct FreeBlock {
    PointF pos;             // mm on the page: left, top staff line
    double width = 0.0;     // mm; 0: not a free block
    String parts;           // see MeasureBase::freeBlockParts
    bool freeTime = false;  // see MeasureBase::freeBlockTime
    int group = 0;          // see MeasureBase::freeBlockGroup
    String nameOffsets;     // see MeasureBase::instrumentNameOffsets
};

//! A block with its music, to put it in another place or score
struct FreeBlockCopy {
    FreeBlock block;
    std::vector<Fraction> lengths; // of the measures
    muse::ByteArray music;         // as in the clipboard. Empty: only the staves
};

//! Free blocks: systems that the user puts anywhere on the page, like the objects of a slide
//! (the data: see MeasureBase::freeBlockPos). Positions and widths are in millimetres on the page.
class EditFreeBlocks
{
public:
    static constexpr double MIN_WIDTH = 25.0;

    //! Moves and resizes the block; a system in the normal flow becomes a free block.
    //! So do the others of its page: they stay where they are.
    static void placeBlock(Score* score, const System* system, const PointF& pos, double width);

    //! Puts a new block with empty measures at the end of the page. Returns its first measure.
    static Measure* addBlock(Score* score, const Page* page, const FreeBlock& block, int measuresCount);

    //! Deletes the block with its music. A page keeps at least one measure: its last block goes off the page.
    static void removeBlock(Score* score, const System* system);

    //! The music goes with the block, after the other blocks of that page. Returns the first measure of the block.
    static Measure* moveToPage(Score* score, const System* system, const Page* page, const PointF& pos);
    static Measure* duplicateBlock(Score* score, const System* system, const PointF& pos);

    static FreeBlockCopy copyBlock(Score* score, const System* system);
    //! Where the copy says. Returns its first measure
    static Measure* pasteBlock(Score* score, const Page* page, const FreeBlockCopy& copy);

    static FreeBlock blockOf(const System* system);
    static void setGroup(Score* score, const System* system, int group);
    static void setParts(Score* score, const System* system, const String& parts);
    static void setFreeTime(Score* score, const System* system, bool freeTime);

    //! The time signature of some staves, from this system on: see EditMeters. Zero: like the others
    static void setMeter(Score* score, const System* system, const std::vector<staff_idx_t>& staves, const Fraction& sig);

    //! At the end of the block
    static void addMeasures(Score* score, const System* system, int count);

    //! A blank page after this one. Returns its measure
    static Measure* addPage(Score* score, const Page* page);
    //! With its blocks and objects. Not the only one
    static void removePage(Score* score, const Page* page);

    //! Texts and shapes
    static void setPageObjects(Score* score, const std::vector<PageObject>& objects);

    //! Kept off the page: a page without any staff still needs a measure (see removeBlock)
    static bool isOffPage(const System* system);
    static PointF offPagePos();

    //! Edits of the music: the measures at the edges of a block stay in it, with its place on the page
    //! joinPrevious: between two blocks, the measure goes in the first one
    static void onMeasureInserted(Score* score, Measure* measure, bool joinPrevious = false);
    static void onRemoveMeasures(Score* score, MeasureBase* first, MeasureBase* last);
};
}
