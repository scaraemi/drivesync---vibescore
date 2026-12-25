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
struct PageText
{
    struct Run {
        String text; // "‹#›": the number of the page
        String font = u"Edwin";
        double size = 12.0; // points
        bool bold = false;
        bool italic = false;
        bool underline = false;
        bool strike = false;
        Color color = Color(0, 0, 0);

        bool operator==(const Run& r) const
        {
            return text == r.text && font == r.font && size == r.size && bold == r.bold && italic == r.italic
                   && underline == r.underline && strike == r.strike && color == r.color;
        }
    };

    struct Paragraph {
        int align = 0; // 0: left, 1: center, 2: right
        std::vector<Run> runs; // at least one, that can be empty (its font is the one of the line)

        bool operator==(const Paragraph& p) const { return align == p.align && runs == p.runs; }
    };

    std::vector<Paragraph> paragraphs;
    int verticalAlign = 0; // 0: top, 1: middle, 2: bottom

    bool operator==(const PageText& t) const { return paragraphs == t.paragraphs && verticalAlign == t.verticalAlign; }

    bool empty() const
    {
        for (const Paragraph& p : paragraphs) {
            for (const Run& r : p.runs) {
                if (!r.text.empty()) {
                    return false;
                }
            }
        }
        return true;
    }
};

//! A text, a shape or a picture put on a page, like the objects of a slide. Everything is in millimetres on the page
struct PageObject
{
    enum class Type {
        Text,
        Shape,      // see `shape`; it can have a text too
        Line,
        Pen,        // freehand
        Image,
        Background, // the whole page, behind everything
    };

    enum class ArrowHead {
        None, Triangle, Open, Circle, Bar
    };

    static constexpr int EVERY_PAGE = -1;

    Type type = Type::Text;
    int page = 0; // index, or EVERY_PAGE
    //! Lines go from the top left to the bottom right: their width and height can be negative
    RectF rect;
    double rotation = 0.0; // degrees, clockwise, around the center
    int group = 0;         // moved together; 0: alone. The blocks of staves too: see MeasureBase::freeBlockGroup

    String shape;          // Shape: see pageobjectshapes.h; Line: empty (straight), "elbow" or "curve"
    Color color = Color(0, 0, 0);       // outline; transparent: none
    Color fill = Color(0, 0, 0, 0);     // transparent: none
    Color fillEnd = Color(0, 0, 0, 0);  // the end of a gradient; transparent: no gradient
    double gradientAngle = 90.0;        // degrees: 0 left to right, 90 top to bottom
    double lineWidth = 0.4;
    int dash = 0;          // 0: solid, 1: dashes, 2: dots, 3: dash and dot
    ArrowHead startHead = ArrowHead::None;
    ArrowHead endHead = ArrowHead::None;
    double opacity = 1.0;
    bool shadow = false;
    bool behind = false;   // behind the music

    PageText text;
    std::vector<PointF> points; // Pen: from 0 to 1 in the rectangle
    muse::ByteArray image;      // the file: PNG, JPEG...
    RectF crop = RectF(0.0, 0.0, 1.0, 1.0); // the part of the picture that is seen in `rect`: 0 to 1

    bool isLine() const { return type == Type::Line; }
    bool canHaveText() const { return type == Type::Text || type == Type::Shape; }
};
}
