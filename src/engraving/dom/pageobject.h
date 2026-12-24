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

#include "../types/types.h"

namespace mu::engraving {
//! A text or a shape put on a page, like the objects of a slide. Everything is in millimetres on the page
struct PageObject
{
    enum class Type {
        Text,
        Rectangle,
        Ellipse,
        Line,
        Arrow,
        Pen, // freehand
    };

    Type type = Type::Text;
    int page = 0; // index
    //! Lines and arrows go from the top left to the bottom right: their width and height can be negative
    RectF rect;
    Color color = Color(0, 0, 0);
    Color fill = Color(0, 0, 0, 0); // transparent: none
    double lineWidth = 0.4;
    bool behind = false; // behind the music

    String text;
    double fontSize = 12.0; // points
    bool bold = false;
    bool italic = false;

    std::vector<PointF> points; // Pen: from 0 to 1 in the rectangle

    bool isLine() const { return type == Type::Line || type == Type::Arrow; }
};
}
