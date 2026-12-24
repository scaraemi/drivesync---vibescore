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

#include <QColor>
#include <QTimer>

#include "engraving/dom/measurebase.h"
#include "engraving/dom/mscore.h"
#include "engraving/dom/page.h"
#include "engraving/dom/part.h"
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
static constexpr double DUPLICATE_OFFSET_MM = 8.0;

static double distance(const PointF& a, const PointF& b)
{
    return std::hypot(a.x() - b.x(), a.y() - b.y());
}

static double distanceToSegment(const PointF& p, const PointF& a, const PointF& b)
{
    const PointF d = b - a;
    const double len2 = d.x() * d.x() + d.y() * d.y();
    const double t = len2 > 0.0 ? std::clamp(((p.x() - a.x()) * d.x() + (p.y() - a.y()) * d.y()) / len2, 0.0, 1.0) : 0.0;
    return distance(p, PointF(a.x() + d.x() * t, a.y() + d.y() * t));
}

static PointF endOf(const RectF& r)
{
    return PointF(r.x() + r.width(), r.y() + r.height());
}

static RectF scaled(const RectF& r, double k)
{
    return RectF(r.x() * k, r.y() * k, r.width() * k, r.height() * k);
}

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
    m_selectedObject = -1;
    m_page = -1;
    m_insertType = Staff;
    m_partsBefore.clear();
    m_action = Action::None;
    m_moved = false;
    m_guides.clear();
    m_callbacks.repaint();
    emit changed();
}

void FreeBlocksTool::onNotationChanged()
{
    if (!m_active) {
        return;
    }
    const Score* s = score();
    if (s && m_selectedObject >= int(s->pageObjects().size())) { // undone
        m_selectedObject = -1;
    }
    if (!m_partsBefore.isEmpty()) {
        // After the change is finished: this is another one
        QTimer::singleShot(0, this, &FreeBlocksTool::showAddedParts);
    }
    emit changed();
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

RectF FreeBlocksTool::objectRect(const PageObject& object) const
{
    const RectF rect = scaled(object.rect, DPMM);
    const std::vector<Page*>& pages = score()->pages();
    return object.page >= 0 && object.page < int(pages.size()) ? rect.translated(pages[object.page]->pos()) : rect;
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

const PageObject* FreeBlocksTool::selectedObject() const
{
    const Score* s = score();
    if (!s || m_selectedObject < 0 || m_selectedObject >= int(s->pageObjects().size())) {
        return nullptr;
    }
    return &s->pageObjects()[m_selectedObject];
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

int FreeBlocksTool::objectAt(const PointF& pos, bool behind) const
{
    const Score* s = score();
    if (!s) {
        return -1;
    }
    const double reach = handleRadius();
    for (int i = int(s->pageObjects().size()) - 1; i >= 0; --i) {
        const PageObject& object = s->pageObjects()[i];
        if (object.behind != behind || object.page >= int(s->pages().size())) {
            continue;
        }

        const RectF line = objectRect(object);
        const RectF r = line.normalized();
        if (object.isLine()) {
            if (distanceToSegment(pos, line.topLeft(), endOf(line)) <= reach) {
                return i;
            }
            continue;
        }
        if (!r.padded(reach).contains(pos)) {
            continue;
        }
        if (object.type == PageObject::Type::Text || object.fill.alpha() > 0) {
            return i;
        }

        // Only the outline: what is inside can be taken too
        if (object.type == PageObject::Type::Rectangle) {
            if (r.width() <= 2.0 * reach || r.height() <= 2.0 * reach || !r.padded(-reach).contains(pos)) {
                return i;
            }
        } else if (object.type == PageObject::Type::Ellipse) {
            const double a = std::max(r.width() * 0.5, 0.001);
            const double b = std::max(r.height() * 0.5, 0.001);
            const PointF d = pos - r.center();
            if (std::abs(std::hypot(d.x() / a, d.y() / b) - 1.0) * std::min(a, b) <= reach) {
                return i;
            }
        } else {
            auto toCanvas = [&line](const PointF& p) {
                return PointF(line.x() + p.x() * line.width(), line.y() + p.y() * line.height());
            };
            for (size_t k = 1; k < object.points.size(); ++k) {
                if (distanceToSegment(pos, toCanvas(object.points[k - 1]), toCanvas(object.points[k])) <= reach) {
                    return i;
                }
            }
        }
    }
    return -1;
}

Page* FreeBlocksTool::pageAt(const PointF& pos) const
{
    const Score* s = score();
    return s ? s->searchPage(pos) : nullptr;
}

//! Of the selected thing, or the last one used
Page* FreeBlocksTool::currentPage() const
{
    const Score* s = score();
    if (!s || s->pages().empty()) {
        return nullptr;
    }
    if (const System* system = selectedSystem()) {
        return const_cast<Page*>(system->page());
    }
    const PageObject* object = selectedObject();
    const int index = object ? object->page : m_page;
    return index >= 0 && index < int(s->pages().size()) ? s->pages()[index] : s->pages().back();
}

std::vector<PointF> FreeBlocksTool::handles() const
{
    if (const System* system = selectedSystem()) {
        const RectF r = blockRect(system);
        return { PointF(r.left(), r.center().y()), PointF(r.right(), r.center().y()) };
    }
    if (const PageObject* object = selectedObject()) {
        const RectF r = objectRect(*object);
        if (object->isLine()) {
            return { r.topLeft(), endOf(r) };
        }
        return { r.topLeft(), r.topRight(), r.bottomRight(), r.bottomLeft() };
    }
    return {};
}

void FreeBlocksTool::selectBlock(int tick)
{
    m_partsBefore.clear();
    m_selectedTick = tick;
    m_selectedObject = -1;
    m_callbacks.repaint();
    emit changed();
}

void FreeBlocksTool::selectObject(int index)
{
    m_partsBefore.clear();
    m_selectedTick = -1;
    m_selectedObject = index;
    m_callbacks.repaint();
    emit changed();
}

int FreeBlocksTool::insertType() const
{
    return m_insertType;
}

void FreeBlocksTool::setInsertType(int type)
{
    if (type < Staff || type > Freehand) {
        return;
    }
    m_insertType = InsertType(type);
    selectBlock(-1);
}

bool FreeBlocksTool::hasBlock() const
{
    return m_active && selectedSystem();
}

bool FreeBlocksTool::blockFreeTime() const
{
    const System* system = selectedSystem();
    return system && system->first()->freeBlockDataMeasure()->freeBlockTime();
}

void FreeBlocksTool::setBlockFreeTime(bool freeTime)
{
    const System* system = selectedSystem();
    if (system && freeTime != blockFreeTime()) {
        m_callbacks.notation()->interaction()->setFreeBlockTime(system, freeTime);
    }
}

QVariantList FreeBlocksTool::blockParts() const
{
    QVariantList result;
    const System* system = selectedSystem();
    if (!system) {
        return result;
    }
    const String& parts = system->first()->freeBlockDataMeasure()->freeBlockParts();
    const StringList ids = parts.split(u',');
    for (const Part* part : score()->parts()) {
        const String id = String::number(part->id().toUint64());
        result << QVariantMap {
            { "id", id.toQString() },
            { "name", part->partName().toQString() },
            { "shown", parts.isEmpty() || ids.contains(id) }
        };
    }
    return result;
}

void FreeBlocksTool::setBlockPartShown(const QString& id, bool shown)
{
    const System* system = selectedSystem();
    if (!system) {
        return;
    }
    QStringList ids;
    for (const QVariant& item : blockParts()) {
        const QVariantMap part = item.toMap();
        if (part["id"].toString() == id ? shown : part["shown"].toBool()) {
            ids << part["id"].toString();
        }
    }
    if (ids.isEmpty()) { // a block has at least one staff
        emit changed();
        return;
    }
    m_callbacks.notation()->interaction()->setFreeBlockParts(system, String::fromQString(ids.join(',')));
}

void FreeBlocksTool::selectInstruments()
{
    m_partsBefore = partIds();
    m_callbacks.selectInstruments();
}

QStringList FreeBlocksTool::partIds() const
{
    QStringList ids;
    if (const Score* s = score()) {
        for (const Part* part : s->parts()) {
            ids << QString::number(part->id().toUint64());
        }
    }
    return ids;
}

//! The instruments just added were for the selected block
void FreeBlocksTool::showAddedParts()
{
    const System* system = selectedSystem();
    if (m_partsBefore.isEmpty() || !system) {
        return;
    }
    QStringList added = partIds();
    added.removeIf([this](const QString& id) { return m_partsBefore.contains(id); });
    if (added.isEmpty()) {
        return;
    }
    m_partsBefore.clear();

    QStringList shown;
    for (const QVariant& item : blockParts()) {
        const QVariantMap part = item.toMap();
        if (part["shown"].toBool() || added.contains(part["id"].toString())) {
            shown << part["id"].toString();
        }
    }
    m_callbacks.notation()->interaction()->setFreeBlockParts(system, String::fromQString(shown.join(',')));
}

//! Like the last block. Always a list, so that the instruments added later do not appear in the blocks already made
String FreeBlocksTool::partsOfNewBlock() const
{
    const Score* s = score();
    for (auto it = s->systems().rbegin(); it != s->systems().rend(); ++it) {
        if (isBlock(*it)) {
            const String& parts = (*it)->first()->freeBlockDataMeasure()->freeBlockParts();
            if (!parts.isEmpty()) {
                return parts;
            }
            break;
        }
    }
    return String::fromQString(partIds().join(','));
}

bool FreeBlocksTool::hasObject() const
{
    return m_active && selectedObject();
}

//! Without a selected object, the style of the next one
QVariantMap FreeBlocksTool::object() const
{
    const PageObject* selected = selectedObject();
    const PageObject& object = selected ? *selected : m_style;
    int type = Staff;
    switch (object.type) {
    case PageObject::Type::Text: type = Text;
        break;
    case PageObject::Type::Rectangle: type = Rectangle;
        break;
    case PageObject::Type::Ellipse: type = Ellipse;
        break;
    case PageObject::Type::Line: type = Line;
        break;
    case PageObject::Type::Arrow: type = Arrow;
        break;
    case PageObject::Type::Pen: type = Freehand;
        break;
    }
    return {
        { "type", selected ? type : int(m_insertType) },
        { "color", object.color.toQColor() },
        { "filled", object.fill.alpha() > 0 },
        { "fill", object.fill.toQColor() },
        { "lineWidth", object.lineWidth },
        { "behind", object.behind },
        { "text", object.text.toQString() },
        { "fontSize", object.fontSize },
        { "bold", object.bold },
        { "italic", object.italic }
    };
}

void FreeBlocksTool::setObjectProperty(const QString& key, const QVariant& value)
{
    auto apply = [&](PageObject& object) {
        if (key == "color") {
            object.color = Color::fromQColor(value.value<QColor>());
        } else if (key == "fill") { // not valid: none
            const QColor fill = value.value<QColor>();
            object.fill = fill.isValid() ? Color::fromQColor(fill) : Color(0, 0, 0, 0);
        } else if (key == "lineWidth") {
            object.lineWidth = value.toDouble();
        } else if (key == "behind") {
            object.behind = value.toBool();
        } else if (key == "text") {
            object.text = String::fromQString(value.toString());
        } else if (key == "fontSize") {
            object.fontSize = std::clamp(value.toDouble(), 4.0, 200.0);
        } else if (key == "bold") {
            object.bold = value.toBool();
        } else if (key == "italic") {
            object.italic = value.toBool();
        }
    };

    if (key != "text" && key != "behind") {
        apply(m_style);
    }

    if (selectedObject()) {
        std::vector<PageObject> objects = score()->pageObjects();
        PageObject& object = objects[m_selectedObject];
        if (key == "text" && object.text == String::fromQString(value.toString())) {
            return;
        }
        apply(object);
        setObjects(objects);
    }
    emit changed();
}

void FreeBlocksTool::setObjects(const std::vector<PageObject>& objects)
{
    m_callbacks.notation()->interaction()->setPageObjects(objects);
    m_callbacks.repaint();
}

int FreeBlocksTool::pagesCount() const
{
    const Score* s = score();
    return s ? int(s->pages().size()) : 0;
}

void FreeBlocksTool::addPage()
{
    const Page* page = currentPage();
    if (!page) {
        return;
    }
    const int index = int(score()->pageIdx(page)) + 1;
    m_callbacks.notation()->interaction()->addBlankPage(page);
    m_page = index;
    selectBlock(-1);

    if (index < pagesCount()) {
        const Page* added = score()->pages()[index];
        m_callbacks.showRect(RectF(added->pos().x(), added->pos().y(), added->width(), added->height()));
    }
}

void FreeBlocksTool::removePage()
{
    const Page* page = currentPage();
    if (!page || pagesCount() < 2) {
        return;
    }
    const int index = int(score()->pageIdx(page));
    m_selectedTick = -1;
    m_selectedObject = -1;
    m_callbacks.notation()->interaction()->removePage(page);
    m_page = std::min(index, pagesCount() - 1);
    selectBlock(-1);
}

void FreeBlocksTool::duplicateSelection()
{
    if (const System* system = selectedSystem()) {
        const PointF pos = (blockRect(system).topLeft() - system->page()->pos()) / DPMM;
        const double height = blockRect(system).height() / DPMM;
        const Fraction tick = m_callbacks.notation()->interaction()->duplicateFreeBlock(
            system, PointF(pos.x(), pos.y() + height + 2.0 * DUPLICATE_OFFSET_MM));
        selectBlock(tick.ticks());
    } else if (const PageObject* selected = selectedObject()) {
        PageObject copy = *selected;
        copy.rect.translate(DUPLICATE_OFFSET_MM, DUPLICATE_OFFSET_MM);
        std::vector<PageObject> objects = score()->pageObjects();
        objects.push_back(copy);
        setObjects(objects);
        selectObject(int(objects.size()) - 1);
    }
}

void FreeBlocksTool::removeSelection()
{
    if (const System* system = selectedSystem()) {
        m_page = int(score()->pageIdx(system->page()));
        m_selectedTick = -1;
        m_callbacks.notation()->interaction()->removeFreeBlock(system);
    } else if (selectedObject()) {
        std::vector<PageObject> objects = score()->pageObjects();
        m_page = objects[m_selectedObject].page;
        objects.erase(objects.begin() + m_selectedObject);
        m_selectedObject = -1;
        setObjects(objects);
    }
    selectBlock(-1);
}

void FreeBlocksTool::pointerPress(const PointF& pos)
{
    m_action = Action::None;
    m_moved = false;
    m_guides.clear();
    m_pressPos = pos;

    if (!score()) {
        return;
    }
    if (const Page* page = pageAt(pos)) {
        m_page = int(score()->pageIdx(page));
    }

    if (m_insertType == Staff) {
        const std::vector<PointF> points = handles();
        for (size_t i = 0; i < points.size(); ++i) {
            if (distance(points[i], pos) <= handleRadius() * 1.8) {
                m_action = Action::Resize;
                m_handle = i;
                const System* system = selectedSystem();
                m_startRect = m_rect = system ? blockRect(system) : objectRect(*selectedObject());
                return;
            }
        }

        int object = objectAt(pos, false);
        const System* system = object < 0 ? systemAt(pos) : nullptr;
        if (object < 0 && !system) {
            object = objectAt(pos, true);
        }
        if (object >= 0) {
            selectObject(object);
            m_action = Action::Move;
            m_startRect = m_rect = objectRect(*selectedObject());
            return;
        }
        if (system) {
            selectBlock(system->firstMeasure()->tick().ticks());
            m_action = Action::Move;
            m_startRect = m_rect = blockRect(system);
            return;
        }
        selectBlock(-1);
    }

    if (pageAt(pos)) {
        m_action = Action::Create;
        m_startRect = m_rect = RectF(pos.x(), pos.y(), 0.0, 0.0);
        m_penPoints = { pos };
    }
}

void FreeBlocksTool::pointerMove(const PointF& pos, Qt::KeyboardModifiers modifiers)
{
    if (m_action == Action::None) {
        return;
    }

    if (m_action == Action::Create && m_insertType == Freehand) {
        if (distance(m_penPoints.back(), pos) >= 0.3 * DPMM) {
            m_penPoints.push_back(pos);
            m_moved = m_penPoints.size() > 2;
        }
        m_callbacks.repaint();
        return;
    }

    PointF delta = pos - m_pressPos;
    if (!m_moved && std::hypot(delta.x(), delta.y()) < MIN_DRAG_MM * DPMM) {
        return;
    }
    m_moved = true;
    m_guides.clear();

    const bool straight = modifiers & Qt::ShiftModifier;
    auto straighten = [](PointF& d) {
        (std::abs(d.x()) > std::abs(d.y()) ? d.ry() : d.rx()) = 0.0;
    };
    const PageObject* object = selectedObject();

    switch (m_action) {
    case Action::Move:
        if (straight) {
            straighten(delta);
        }
        m_rect = m_startRect.translated(delta);
        if (!(modifiers & Qt::AltModifier)) {
            snapMove(pageAt(m_rect.normalized().center()));
        }
        break;
    case Action::Resize:
        if (!object) {
            const double minWidth = EditFreeBlocks::MIN_WIDTH * DPMM;
            const double width = std::max(m_startRect.width() + (m_handle == 0 ? -delta.x() : delta.x()), minWidth);
            m_rect = RectF(m_handle == 0 ? m_startRect.right() - width : m_startRect.x(), m_startRect.y(), width, m_startRect.height());
        } else if (object->isLine()) {
            const PointF fixed = m_handle == 0 ? endOf(m_startRect) : m_startRect.topLeft();
            PointF d = pos - fixed;
            if (straight) {
                straighten(d);
            }
            m_rect = m_handle == 0 ? RectF(fixed.x() + d.x(), fixed.y() + d.y(), -d.x(), -d.y())
                     : RectF(fixed.x(), fixed.y(), d.x(), d.y());
        } else {
            const double minSize = 2.0 * DPMM;
            const bool left = m_handle == 0 || m_handle == 3;
            const bool top = m_handle < 2;
            const double width = std::max(m_startRect.width() + (left ? -delta.x() : delta.x()), minSize);
            const double height = std::max(m_startRect.height() + (top ? -delta.y() : delta.y()), minSize);
            m_rect = RectF(left ? m_startRect.right() - width : m_startRect.x(),
                           top ? m_startRect.bottom() - height : m_startRect.y(), width, height);
        }
        break;
    case Action::Create:
        if (m_insertType == Line || m_insertType == Arrow) {
            if (straight) {
                straighten(delta);
            }
            m_rect = RectF(m_pressPos.x(), m_pressPos.y(), delta.x(), delta.y());
        } else {
            m_rect = RectF(std::min(pos.x(), m_pressPos.x()), std::min(pos.y(), m_pressPos.y()), std::abs(delta.x()), std::abs(delta.y()));
        }
        break;
    case Action::None:
        break;
    }

    m_callbacks.repaint();
}

//! Aligns the moved thing to the margins and the middle of the page, and to the other blocks and objects
void FreeBlocksTool::snapMove(const Page* page)
{
    if (!page) {
        return;
    }

    const System* moved = selectedSystem();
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

    const std::vector<PageObject>& objects = score()->pageObjects();
    for (int i = 0; i < int(objects.size()); ++i) {
        if (i == m_selectedObject || objects[i].page != int(score()->pageIdx(page))) {
            continue;
        }
        const RectF r = objectRect(objects[i]).normalized();
        tryX(m_rect.left(), r.left());
        tryX(m_rect.right(), r.right());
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

void FreeBlocksTool::place(const RectF& rect)
{
    const System* system = selectedSystem();
    const PageObject* object = selectedObject();
    const Page* from = currentPage();
    if (!from || (!system && !object)) {
        return;
    }

    const RectF outer = rect.normalized();
    const Page* page = pageAt(outer.center());
    if (!page) {
        page = from;
    }

    // Part of it stays on the page, or it could not be taken back
    const double keep = 10.0 * DPMM;
    const PointF outerPos = outer.topLeft() - page->pos();
    const PointF pos(std::clamp(outerPos.x(), std::min(0.0, keep - outer.width()), page->width() - keep),
                     std::clamp(outerPos.y(), system ? 0.0 : std::min(0.0, keep - outer.height()), page->height() - keep));

    m_page = int(score()->pageIdx(page));

    if (object) {
        std::vector<PageObject> objects = score()->pageObjects();
        PageObject& changed = objects[m_selectedObject];
        changed.page = m_page;
        changed.rect = scaled(rect.translated(pos - outerPos - page->pos()), 1.0 / DPMM);
        setObjects(objects);
    } else if (page != from) {
        // It keeps its width
        selectBlock(m_callbacks.notation()->interaction()->moveFreeBlockToPage(system, page, pos / DPMM).ticks());
    } else {
        m_callbacks.notation()->interaction()->placeFreeBlock(system, pos / DPMM, rect.width() / DPMM);
    }
}

//! What was drawn (or only a click: the default size)
void FreeBlocksTool::create()
{
    const Page* page = pageAt(m_pressPos);
    if (!page) {
        return;
    }
    INotationInteractionPtr interaction = m_callbacks.notation()->interaction();

    if (m_insertType == Staff || m_insertType == FreeStaff) {
        FreeBlock block;
        const double sp = score()->style().spatium();
        block.width = m_rect.width() / DPMM;
        if (block.width < EditFreeBlocks::MIN_WIDTH) {
            block.width = DEFAULT_WIDTH_MM;
        }
        // The staff goes in the middle of the drawn height
        block.pos = (PointF(m_rect.left(), m_rect.top() + std::max(0.0, m_rect.height() * 0.5 - 2.0 * sp)) - page->pos()) / DPMM;
        block.parts = partsOfNewBlock();
        block.freeTime = m_insertType == FreeStaff;
        const int measures = std::max(1, int(std::lround(block.width / MEASURE_WIDTH_MM)));
        m_insertType = Staff;
        selectBlock(interaction->addFreeBlock(page, block, measures).ticks());
        return;
    }

    PageObject object = m_style;
    object.page = int(score()->pageIdx(page));
    RectF rect = m_rect;

    switch (m_insertType) {
    case Text:
        object.type = PageObject::Type::Text;
        if (rect.width() < 5.0 * DPMM) {
            rect.setWidth(70.0 * DPMM);
        }
        rect.setHeight(std::max(rect.height(), 8.0 * DPMM));
        break;
    case Rectangle:
    case Ellipse:
        object.type = m_insertType == Rectangle ? PageObject::Type::Rectangle : PageObject::Type::Ellipse;
        if (!m_moved) {
            rect = RectF(rect.x(), rect.y(), 40.0 * DPMM, 25.0 * DPMM);
        }
        break;
    case Line:
    case Arrow:
        object.type = m_insertType == Line ? PageObject::Type::Line : PageObject::Type::Arrow;
        if (!m_moved) {
            rect = RectF(rect.x(), rect.y(), 40.0 * DPMM, 0.0);
        }
        break;
    case Freehand: {
        if (!m_moved) {
            return;
        }
        object.type = PageObject::Type::Pen;
        double left = m_penPoints.front().x();
        double right = left;
        double top = m_penPoints.front().y();
        double bottom = top;
        for (const PointF& p : m_penPoints) {
            left = std::min(left, p.x());
            right = std::max(right, p.x());
            top = std::min(top, p.y());
            bottom = std::max(bottom, p.y());
        }
        rect = RectF(left, top, std::max(right - left, 0.1 * DPMM), std::max(bottom - top, 0.1 * DPMM));
        for (const PointF& p : m_penPoints) {
            object.points.emplace_back((p.x() - rect.x()) / rect.width(), (p.y() - rect.y()) / rect.height());
        }
        break;
    }
    case Staff:
    case FreeStaff:
        break;
    }

    object.rect = scaled(rect.translated(PointF() - page->pos()), 1.0 / DPMM);

    std::vector<PageObject> objects = score()->pageObjects();
    objects.push_back(object);
    setObjects(objects);

    if (m_insertType == Freehand) { // more strokes can follow
        emit changed();
        return;
    }

    const bool isText = m_insertType == Text;
    m_insertType = Staff;
    selectObject(int(objects.size()) - 1);
    if (isText) {
        emit textEditRequested();
    }
}

void FreeBlocksTool::pointerRelease(const PointF&)
{
    const Action action = m_action;
    m_action = Action::None;
    m_guides.clear();

    if (score()) {
        if (action == Action::Create && (m_moved || m_insertType != Staff)) {
            create();
        } else if ((action == Action::Move || action == Action::Resize) && m_moved) {
            place(m_rect);
        }
    }

    m_moved = false;
    m_penPoints.clear();
    m_callbacks.repaint();
}

void FreeBlocksTool::doubleClick(const PointF& pos)
{
    if (m_insertType != Staff) {
        return;
    }
    // Like in a slide: into the object, here to write its text or its music
    if (const PageObject* object = selectedObject()) {
        if (object->type == PageObject::Type::Text) {
            m_action = Action::None;
            emit textEditRequested();
        }
    } else if (systemAt(pos)) {
        setActive(false);
    }
}

bool FreeBlocksTool::isPointerDown() const
{
    return m_action != Action::None;
}

bool FreeBlocksTool::acceptsKey(int key, Qt::KeyboardModifiers modifiers) const
{
    const bool hasSelection = selectedSystem() || selectedObject();
    switch (key) {
    case Qt::Key_Escape:
        return true;
    case Qt::Key_D:
        return hasSelection && (modifiers & Qt::ControlModifier);
    case Qt::Key_Delete:
    case Qt::Key_Backspace:
    case Qt::Key_Left:
    case Qt::Key_Right:
    case Qt::Key_Up:
    case Qt::Key_Down:
        return hasSelection;
    default:
        return false;
    }
}

bool FreeBlocksTool::keyPress(int key, Qt::KeyboardModifiers modifiers)
{
    if (!acceptsKey(key, modifiers)) {
        return false;
    }

    if (key == Qt::Key_Escape) {
        if (m_action != Action::None) {
            m_action = Action::None;
            m_guides.clear();
            m_callbacks.repaint();
        } else if (m_insertType != Staff) {
            setInsertType(Staff);
        } else if (selectedSystem() || selectedObject()) {
            selectBlock(-1);
        } else {
            setActive(false);
        }
        return true;
    }

    if (m_action != Action::None) {
        return true; // the mouse is moving it
    }

    if (key == Qt::Key_D) {
        duplicateSelection();
        return true;
    }
    if (key == Qt::Key_Delete || key == Qt::Key_Backspace) {
        removeSelection();
        return true;
    }

    const double step = (modifiers & Qt::ShiftModifier ? 10.0 : 1.0) * DPMM;
    const System* system = selectedSystem();
    RectF rect = system ? blockRect(system) : objectRect(*selectedObject());
    rect.translate(key == Qt::Key_Left ? -step : key == Qt::Key_Right ? step : 0.0,
                   key == Qt::Key_Up ? -step : key == Qt::Key_Down ? step : 0.0);
    place(rect);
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

    const PageObject* object = selectedObject();
    for (const PageObject& other : s->pageObjects()) {
        const bool isSelected = &other == object;
        // The lines and shapes are seen anyway
        if ((isSelected && !other.isLine()) || other.type == PageObject::Type::Text) {
            painter->setPen(isSelected ? Pen(FRAME_COLOR, 1.5 * px) : Pen(faint, px, PenStyle::DashLine));
            painter->drawRect(objectRect(other));
        }
    }

    if (m_action == Action::None) {
        painter->setPen(Pen(Color::WHITE, 1.5 * px));
        painter->setBrush(Brush(FRAME_COLOR));
        for (const PointF& p : handles()) {
            painter->drawEllipse(p, handleRadius(), handleRadius());
        }
        painter->setBrush(BrushStyle::NoBrush);
    }

    if (m_action == Action::Create && m_insertType == Freehand) {
        painter->setPen(Pen(m_style.color, m_style.lineWidth * DPMM, PenStyle::SolidLine, PenCapStyle::RoundCap,
                            PenJoinStyle::RoundJoin));
        painter->drawPolyline(m_penPoints.data(), m_penPoints.size());
    } else if (m_moved && m_action != Action::None) {
        const bool isLine = m_action == Action::Create ? m_insertType == Line || m_insertType == Arrow : object && object->isLine();
        Color fill = GUIDE_COLOR;
        fill.setAlpha(40);
        painter->setPen(Pen(GUIDE_COLOR, 1.5 * px));
        if (isLine) {
            painter->drawLine(m_rect.topLeft(), endOf(m_rect));
        } else {
            painter->setBrush(Brush(fill));
            painter->drawRect(m_action == Action::Create || object ? m_rect : frame(m_rect));
        }
        painter->setPen(Pen(GUIDE_COLOR, px, PenStyle::DashLine));
        painter->drawLines(m_guides);
    }

    painter->restore();
}
