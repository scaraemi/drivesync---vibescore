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

#include "draw/types/font.h"

#include "../../dom/pageobject.h"

namespace mu::engraving::rendering::score {
struct PageTextPiece {
    double x = 0.0;
    String text;
    const PageText::Run* run = nullptr;
};

struct PageTextLine {
    double baseline = 0.0;
    std::vector<PageTextPiece> pieces;
};

//! In canvas units, from the top left of the box
struct PageTextLayout {
    std::vector<PageTextLine> lines;
    double height = 0.0;
};

muse::draw::Font fontOf(const PageText::Run& run);
//! The room for the text in the rectangle of the object, in mm
RectF textBox(const PageObject& object);
PageTextLayout layoutPageText(const PageText& text, double width, int pageNumber);
}
