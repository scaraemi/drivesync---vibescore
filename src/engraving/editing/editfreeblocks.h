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

#include "../types/types.h"

namespace mu::engraving {
class Measure;
class MeasureBase;
class Score;
class System;

//! Free blocks: systems that the user puts anywhere on the page, like the objects of a slide
//! (the data: see MeasureBase::freeBlockPos). Positions and widths are in millimetres on the page.
class EditFreeBlocks
{
public:
    static constexpr double MIN_WIDTH = 25.0;

    //! Moves and resizes the block; a system in the normal flow becomes a free block.
    //! So do the others of its page: they stay where they are.
    static void placeBlock(Score* score, const System* system, const PointF& pos, double width);

    //! Puts a new block with empty measures at the end of the score. Returns its first measure.
    static Measure* addBlock(Score* score, const PointF& pos, double width, int measuresCount);

    //! Deletes the block with its music. A score keeps at least one measure: the last block goes off the page.
    static void removeBlock(Score* score, const System* system);

    //! Edits of the music: the measures at the edges of a block stay in it, with its place on the page
    static void onMeasureInserted(Score* score, Measure* measure);
    static void onRemoveMeasures(Score* score, MeasureBase* first, MeasureBase* last);

    //! Kept off the page: a page without any staff still needs a measure (see removeBlock)
    static bool isOffPage(const System* system);
    static PointF offPagePos();
};
}
