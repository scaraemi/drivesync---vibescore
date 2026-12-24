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

#include "freeblockstool.h"

#include <algorithm>
#include <cmath>

#include "engraving/dom/measurebase.h"
#include "engraving/dom/mscore.h"
#include "engraving/dom/page.h"
#include "engraving/dom/score.h"
#include "engraving/dom/system.h"
#include "engraving/editing/editfreeblocks.h"

#include "notation/inotationelements.h"
#include "notation/inotationinteraction.h"
#include "notation/inotationnoteinput.h"

using namespace muse;
using namespace muse::draw;
using namespace mu::notation;
using namespace mu::engraving;

static const Color FRAME_COLOR(214, 0, 143);
static const Color GUIDE_COLOR(0, 150, 190);

static constexpr double MIN_DRAG_MM = 1.0;
static constexpr double SNAP_MM = 1.5;
static constexpr double DEFAULT_WIDTH_MM = 90.0;
static constexpr double MEASURE_WIDTH_MM = 40.0; // for the number of measures of a new block

FreeBlocksTool::FreeBlocksTool(const Callbacks& callbacks)
    : m_callbacks(callbacks)
{
}

bool FreeBlocksTool::isActive() const
{
    return m_active;
}

void FreeBlocksTool::setActive(bool active)
{
    INotationPtr notation = m_callbacks.notation();
    if (m_active == active || (active && !notation)) {
        return;
    }

    if (active) {
        // The blocks are on pages
        if (notation->viewMode() != ViewMode::PAGE) {
            notation->setViewMode(ViewMode::PAGE);
        }
        INotationInteractionPtr interaction = notation->interaction();
        if (interaction->isTextEditingStarted()) {
            interaction->endEditText();
        }
        if (interaction->noteInput()->isNoteInputMode()) {
            interaction->noteInput()->endNoteInput();
        }
        interaction->clearSelection();
    }

    m_active = active;
    reset();
    m_callbacks.activeChanged();
}

void FreeBlocksTool::reset()
{
    m_selectedTick = -1;
    m_action = Action::None;
    m_moved = false;
    m_guides.clear();
    m_callbacks.repaint();
}

bool FreeBlocksTool::isBlankPage() const
{
    const Score* s = score();
    return s && !s->systems().empty() && std::all_of(s->systems().begin(), s->systems().end(), &EditFreeBlocks::isOffPage);
}

Score* FreeBlocksTool::score() const
{
    INotationPtr notation = m_callbacks.notation();
    return notation ? notation->elements()->msScore() : nullptr;
}

double FreeBlocksTool::handleRadius() const
{
    return 7.0 / std::max(m_callbacks.scaling(), 0.01);
}

bool FreeBlocksTool::isBlock(const System* system) const
{
    return system->page() && system->firstMeasure() && !EditFreeBlocks::isOffPage(system);
}

RectF FreeBlocksTool::blockRect(const System* system) const
{
    const PointF pos = system->canvasPos();
    return RectF(pos.x(), pos.y(), system->width(), system->ldata()->bbox().height());
}

System* FreeBlocksTool::selectedSystem() const
{
    const Score* s = score();
    if (!s || m_selectedTick < 0) {
        return nullptr;
    }
    for (System* system : s->systems()) {
        if (isBlock(system) && system->firstMeasure()->tick().ticks() == m_selectedTick) {
            return system;
        }
    }
    return nullptr;
}

System* FreeBlocksTool::systemAt(const PointF& pos) const
{
    const Score* s = score();
    if (!s) {
        return nullptr;
    }
    const double margin = 2.5 * s->style().spatium();
    for (auto it = s->systems().rbegin(); it != s->systems().rend(); ++it) {
        if (isBlock(*it) && blockRect(*it).adjusted(-margin * 0.5, -margin, margin * 0.5, margin).contains(pos)) {
            return *it;
        }
    }
    return nullptr;
}

Page* FreeBlocksTool::pageAt(const PointF& pos) const
{
    const Score* s = score();
    return s ? s->searchPage(pos) : nullptr;
}

void FreeBlocksTool::select(const System* system)
{
    m_selectedTick = system ? system->firstMeasure()->tick().ticks() : -1;
}

bool FreeBlocksTool::pointerPress(const PointF& pos)
{
    m_action = Action::None;
    m_moved = false;
    m_guides.clear();
    m_pressPos = pos;

    if (const System* selected = selectedSystem()) {
        const RectF r = blockRect(selected);
        const double reach = handleRadius() * 1.8;
        const PointF left(r.left(), r.center().y());
        const PointF right(r.right(), r.center().y());
        auto isNear = [&](const PointF& p) { return std::hypot(p.x() - pos.x(), p.y() - pos.y()) <= reach; };
        if (isNear(right) || isNear(left)) {
            m_action = isNear(right) ? Action::ResizeRight : Action::ResizeLeft;
            m_startRect = m_rect = r;
            return true;
        }
    }

    if (const System* system = systemAt(pos)) {
        select(system);
        m_action = Action::Move;
        m_startRect = m_rect = blockRect(system);
        m_callbacks.repaint();
        return true;
    }

    select(nullptr);
    m_callbacks.repaint();

    // A new block goes after the others, so on the last page
    const Page* page = pageAt(pos);
    if (!page || page != score()->pages().back()) {
        return false;
    }

    m_action = Action::Create;
    m_startRect = m_rect = RectF(pos, PointF(pos));
    return true;
}

void FreeBlocksTool::pointerMove(const PointF& pos, Qt::KeyboardModifiers modifiers)
{
    if (m_action == Action::None) {
        return;
    }

    PointF delta = pos - m_pressPos;
    if (!m_moved && std::hypot(delta.x(), delta.y()) < MIN_DRAG_MM * DPMM) {
        return;
    }
    m_moved = true;
    m_guides.clear();

    const double minWidth = EditFreeBlocks::MIN_WIDTH * DPMM;

    switch (m_action) {
    case Action::Move:
        if (modifiers & Qt::ShiftModifier) { // straight
            (std::abs(delta.x()) > std::abs(delta.y()) ? delta.ry() : delta.rx()) = 0.0;
        }
        m_rect = m_startRect.translated(delta);
        if (!(modifiers & Qt::AltModifier)) {
            snapMove(selectedSystem());
        }
        break;
    case Action::ResizeRight:
        m_rect.setWidth(std::max(m_startRect.width() + delta.x(), minWidth));
        break;
    case Action::ResizeLeft: {
        const double width = std::max(m_startRect.width() - delta.x(), minWidth);
        m_rect = RectF(m_startRect.right() - width, m_startRect.y(), width, m_startRect.height());
        break;
    }
    case Action::Create:
        m_rect = RectF(std::min(pos.x(), m_pressPos.x()), std::min(pos.y(), m_pressPos.y()), std::abs(delta.x()), std::abs(delta.y()));
        break;
    case Action::None:
        break;
    }

    m_callbacks.repaint();
}

//! Aligns the moved block to the margins and the middle of the page, and to the other blocks
void FreeBlocksTool::snapMove(const System* moved)
{
    if (!moved) {
        return;
    }

    const Page* page = moved->page();
    const PointF pagePos = page->pos();
    const double reach = SNAP_MM * DPMM;

    double bestX = reach;
    double bestY = reach;
    double dx = 0.0;
    double dy = 0.0;
    double guideX = 0.0;
    double guideY = 0.0;

    auto tryX = [&](double edge, double target) {
        if (std::abs(target - edge) < bestX) {
            bestX = std::abs(target - edge);
            dx = target - edge;
            guideX = target;
        }
    };
    auto tryY = [&](double edge, double target) {
        if (std::abs(target - edge) < bestY) {
            bestY = std::abs(target - edge);
            dy = target - edge;
            guideY = target;
        }
    };

    tryX(m_rect.left(), pagePos.x() + page->lm());
    tryX(m_rect.right(), pagePos.x() + page->width() - page->rm());
    tryX(m_rect.center().x(), pagePos.x() + page->width() * 0.5);

    for (const System* other : page->systems()) {
        if (other == moved || !isBlock(other)) {
            continue;
        }
        const RectF r = blockRect(other);
        tryX(m_rect.left(), r.left());
        tryX(m_rect.right(), r.right());
        tryX(m_rect.left(), r.right());
        tryX(m_rect.right(), r.left());
        tryY(m_rect.top(), r.top());
    }

    m_rect.translate(dx, dy);

    if (bestX < reach) {
        m_guides.push_back(LineF(guideX, pagePos.y(), guideX, pagePos.y() + page->height()));
    }
    if (bestY < reach) {
        m_guides.push_back(LineF(pagePos.x(), guideY, pagePos.x() + page->width(), guideY));
    }
}

void FreeBlocksTool::place(const System* system, const RectF& rect)
{
    const Page* page = system->page();
    // Part of the block stays on the page, or it could not be taken back
    const double keep = 10.0 * DPMM;
    PointF pos = rect.topLeft() - page->pos();
    pos.setX(std::clamp(pos.x(), keep - rect.width(), page->width() - keep));
    pos.setY(std::clamp(pos.y(), 0.0, page->height() - keep));

    m_callbacks.notation()->interaction()->placeFreeBlock(system, pos / DPMM, rect.width() / DPMM);
}

void FreeBlocksTool::pointerRelease(const PointF&)
{
    const Action action = m_action;
    const bool moved = m_moved;
    m_action = Action::None;
    m_moved = false;
    m_guides.clear();

    INotationPtr notation = m_callbacks.notation();
    if (!notation) {
        return;
    }

    if (action == Action::Create && moved) {
        const Page* page = score()->pages().back();
        const double sp = score()->style().spatium();
        double width = m_rect.width() / DPMM;
        if (width < EditFreeBlocks::MIN_WIDTH) {
            width = DEFAULT_WIDTH_MM;
        }
        // The staff goes in the middle of the drawn height
        const PointF pos = PointF(m_rect.left(), m_rect.top() + std::max(0.0, m_rect.height() * 0.5 - 2.0 * sp)) - page->pos();
        const int measures = std::max(1, int(std::lround(width / MEASURE_WIDTH_MM)));
        m_selectedTick = notation->interaction()->addFreeBlock(pos / DPMM, width, measures).ticks();
    } else if (action != Action::None && moved) {
        if (const System* system = selectedSystem()) {
            place(system, m_rect);
        }
    }

    m_callbacks.repaint();
}

void FreeBlocksTool::doubleClick(const PointF& pos)
{
    // Like in a slide: into the object, here to write its music
    if (systemAt(pos)) {
        setActive(false);
    }
}

bool FreeBlocksTool::isPointerDown() const
{
    return m_action != Action::None;
}

bool FreeBlocksTool::acceptsKey(int key) const
{
    switch (key) {
    case Qt::Key_Escape:
        return true;
    case Qt::Key_Delete:
    case Qt::Key_Backspace:
    case Qt::Key_Left:
    case Qt::Key_Right:
    case Qt::Key_Up:
    case Qt::Key_Down:
        return selectedSystem() != nullptr;
    default:
        return false;
    }
}

bool FreeBlocksTool::keyPress(int key, Qt::KeyboardModifiers modifiers)
{
    if (!acceptsKey(key)) {
        return false;
    }

    if (key == Qt::Key_Escape) {
        if (m_action != Action::None) {
            m_action = Action::None;
            m_guides.clear();
        } else if (m_selectedTick >= 0) {
            select(nullptr);
        } else {
            setActive(false);
        }
        m_callbacks.repaint();
        return true;
    }

    if (m_action != Action::None) {
        return true; // the mouse is moving it
    }

    const System* system = selectedSystem();

    if (key == Qt::Key_Delete || key == Qt::Key_Backspace) {
        select(nullptr);
        m_callbacks.notation()->interaction()->removeFreeBlock(system);
        m_callbacks.repaint();
        return true;
    }

    const double step = (modifiers & Qt::ShiftModifier ? 10.0 : 1.0) * DPMM;
    RectF rect = blockRect(system);
    rect.translate(key == Qt::Key_Left ? -step : key == Qt::Key_Right ? step : 0.0,
                   key == Qt::Key_Up ? -step : key == Qt::Key_Down ? step : 0.0);
    place(system, rect);
    m_callbacks.repaint();
    return true;
}

void FreeBlocksTool::paint(Painter* painter) const
{
    const Score* s = score();
    if (!m_active || !s || m_callbacks.notation()->viewMode() != ViewMode::PAGE) {
        return;
    }

    const double px = 1.0 / std::max(m_callbacks.scaling(), 0.01);
    const double margin = 2.5 * s->style().spatium();
    auto frame = [margin](const RectF& r) { return r.adjusted(-margin * 0.5, -margin, margin * 0.5, margin); };

    painter->save();
    painter->setAntialiasing(true);
    painter->setBrush(BrushStyle::NoBrush);

    Color faint = FRAME_COLOR;
    faint.setAlpha(110);
    const System* selected = selectedSystem();
    for (const System* system : s->systems()) {
        if (!isBlock(system)) {
            continue;
        }
        painter->setPen(system == selected ? Pen(FRAME_COLOR, 2.0 * px) : Pen(faint, px, PenStyle::DashLine));
        painter->drawRect(frame(blockRect(system)));
    }

    if (selected && m_action == Action::None) {
        const RectF r = blockRect(selected);
        painter->setPen(Pen(Color::WHITE, 1.5 * px));
        painter->setBrush(Brush(FRAME_COLOR));
        painter->drawEllipse(PointF(r.left(), r.center().y()), handleRadius(), handleRadius());
        painter->drawEllipse(PointF(r.right(), r.center().y()), handleRadius(), handleRadius());
        painter->setBrush(BrushStyle::NoBrush);
    }

    if (m_moved && m_action != Action::None) {
        Color fill = GUIDE_COLOR;
        fill.setAlpha(40);
        painter->setPen(Pen(GUIDE_COLOR, 1.5 * px));
        painter->setBrush(Brush(fill));
        painter->drawRect(m_action == Action::Create ? m_rect : frame(m_rect));
        painter->setPen(Pen(GUIDE_COLOR, px, PenStyle::DashLine));
        painter->drawLines(m_guides);
    }

    painter->restore();
}
