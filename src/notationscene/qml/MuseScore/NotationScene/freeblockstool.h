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

#include <functional>
#include <vector>

#include <Qt>

#include "draw/painter.h"
#include "draw/types/geometry.h"

#include "notation/inotation.h"

namespace mu::engraving {
class Page;
class Score;
class System;
}

namespace mu::notation {
//! "Arrange" in the notation view: the systems are blocks on the page, like the objects of a slide.
//! Drag a block to move it, its side handles to change the width, blank paper to draw a new one.
class FreeBlocksTool
{
public:
    struct Callbacks {
        std::function<INotationPtr()> notation;
        std::function<double()> scaling;
        std::function<void()> repaint;
        std::function<void()> activeChanged;
    };

    explicit FreeBlocksTool(const Callbacks& callbacks);

    bool isActive() const;
    void setActive(bool active);

    void reset(); // another score
    bool isBlankPage() const; // no staff on the page

    //! False if the point is out of the pages (the view moves the canvas then)
    bool pointerPress(const muse::PointF& pos);
    void pointerMove(const muse::PointF& pos, Qt::KeyboardModifiers modifiers);
    void pointerRelease(const muse::PointF& pos);
    void doubleClick(const muse::PointF& pos);
    bool isPointerDown() const;

    bool acceptsKey(int key) const;
    bool keyPress(int key, Qt::KeyboardModifiers modifiers);

    void paint(muse::draw::Painter* painter) const;

private:
    enum class Action {
        None, Move, ResizeLeft, ResizeRight, Create
    };

    mu::engraving::Score* score() const;
    double handleRadius() const;

    mu::engraving::System* selectedSystem() const;
    mu::engraving::System* systemAt(const muse::PointF& pos) const;
    mu::engraving::Page* pageAt(const muse::PointF& pos) const;
    bool isBlock(const mu::engraving::System* system) const;
    muse::RectF blockRect(const mu::engraving::System* system) const; // canvas

    void select(const mu::engraving::System* system);
    void snapMove(const mu::engraving::System* moved);
    void place(const mu::engraving::System* system, const muse::RectF& rect);

    Callbacks m_callbacks;
    bool m_active = false;

    int m_selectedTick = -1; // the block that starts here (systems are made again at each layout)

    Action m_action = Action::None;
    bool m_moved = false;
    muse::PointF m_pressPos;
    muse::RectF m_startRect;
    muse::RectF m_rect;         // where the block goes
    std::vector<muse::LineF> m_guides;
};
}
