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

#include "../../types/types.h"

namespace mu::engraving {
struct PageObject;
}

namespace mu::engraving::rendering::score {
struct ShapeContour {
    std::vector<PointF> points;
    bool closed = true; // otherwise only a line, not filled
};

struct ShapeName {
    const char16_t* id;
    const char* category; // "basic", "arrows", "stars", "callouts", "signs"
};

//! What the user can choose from
const std::vector<ShapeName>& pageObjectShapeNames();

//! The shape in a rectangle at the origin, with this size
std::vector<ShapeContour> shapeContours(const String& shape, double width, double height);

//! A line from the origin to this point: straight (no shape), "elbow" or "curve"
std::vector<PointF> linePoints(const String& shape, const PointF& end);
}
