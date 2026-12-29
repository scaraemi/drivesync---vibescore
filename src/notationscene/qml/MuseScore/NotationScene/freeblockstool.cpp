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
#include <map>
#include <set>

#include <QBuffer>
#include <QClipboard>
#include <QColor>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QImage>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMimeData>
#include <QQuickTextDocument>
#include <QSettings>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTimer>
#include <QUrl>

#include "global/containers.h"
#include "global/io/buffer.h"
#include "global/translation.h"

#include "engraving/dom/instrumentname.h"
#include "engraving/dom/measure.h"
#include "engraving/dom/mscore.h"
#include "engraving/dom/page.h"
#include "engraving/dom/part.h"
#include "engraving/dom/score.h"
#include "engraving/dom/segment.h"
#include "engraving/dom/sig.h"
#include "engraving/dom/staff.h"
#include "engraving/dom/system.h"
#include "engraving/rendering/score/pageobjectpaint.h"
#include "engraving/rendering/score/pageobjectshapes.h"
#include "engraving/rendering/score/pageobjecttext.h"
#include "engraving/rw/pageobjectsrw.h"
#include "engraving/rw/xmlreader.h"
#include "engraving/rw/xmlwriter.h"

#include "notation/inotationelements.h"
#include "notation/inotationinteraction.h"
#include "notation/inotationnoteinput.h"
#include "notation/inotationselection.h"
#include "notation/inotationstyle.h"
#include "notation/internal/inotationundostack.h"

#include "log.h"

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
static constexpr double LEAVE_STAFF_MM = 12.0;   // a click farther than this from the staves is on the page
static constexpr double MUSIC_GRID_REACH_MM = 40.0;
static constexpr int MAX_IMAGE_SIZE = 3000;      // pixels

static constexpr size_t ROTATE_HANDLE = 8;

static const QString CLIPBOARD_TYPE("application/x-deriva-page-objects");

namespace {
struct PageClipboard {
    int page = -1;
    std::vector<PageObject> objects;
    std::vector<FreeBlockCopy> blocks;
};

PageClipboard s_clipboard;

//! What is done until the end of the scope is one step for "undo"
class OneUndoStep
{
public:
    OneUndoStep(INotationPtr notation)
        : m_stack(notation->undoStack()), m_start(m_stack->currentStateIndex()) {}
    ~OneUndoStep()
    {
        if (m_stack->currentStateIndex() > m_start + 1) {
            m_stack->mergeCommands(m_start);
        }
    }

private:
    INotationUndoStackPtr m_stack;
    size_t m_start = 0;
};
}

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

static PointF rotated(const PointF& p, const PointF& center, double degrees)
{
    if (degrees == 0.0) {
        return p;
    }
    const double a = degrees * M_PI / 180.0;
    const PointF d = p - center;
    return PointF(center.x() + d.x() * std::cos(a) - d.y() * std::sin(a), center.y() + d.x() * std::sin(a) + d.y() * std::cos(a));
}

static bool isInside(const PointF& p, const std::vector<PointF>& polygon)
{
    bool inside = false;
    for (size_t i = 0, j = polygon.size() - 1; i < polygon.size(); j = i++) {
        const PointF& a = polygon[i];
        const PointF& b = polygon[j];
        if ((a.y() > p.y()) != (b.y() > p.y()) && p.x() < (b.x() - a.x()) * (p.y() - a.y()) / (b.y() - a.y()) + a.x()) {
            inside = !inside;
        }
    }
    return inside;
}

static RectF united(const RectF& a, const RectF& b)
{
    const double left = std::min(a.left(), b.left());
    const double top = std::min(a.top(), b.top());
    return RectF(left, top, std::max(a.right(), b.right()) - left, std::max(a.bottom(), b.bottom()) - top);
}

static void straighten(PointF& d)
{
    (std::abs(d.x()) > std::abs(d.y()) ? d.ry() : d.rx()) = 0.0;
}

static Color toColor(const QVariant& value) // not valid: none
{
    const QColor color = value.value<QColor>();
    return color.isValid() ? Color::fromQColor(color) : Color(0, 0, 0, 0);
}

FreeBlocksTool::FreeBlocksTool(const Callbacks& callbacks)
    : m_callbacks(callbacks)
{
    const QSettings settings;
    m_gridVisible = settings.value("arrange/gridVisible", false).toBool();
    m_gridSnap = settings.value("arrange/gridSnap", false).toBool();
    m_gridSize = std::clamp(settings.value("arrange/gridSize", 5.0).toDouble(), 0.5, 100.0);
    m_musicGridVisible = settings.value("arrange/musicGridVisible", false).toBool();
    m_musicGridSnap = settings.value("arrange/musicGridSnap", true).toBool();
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
    } else {
        finishTextEditing();
    }

    m_active = active;
    reset();
    if (active && isBlankPage()) {
        m_insertType = NewStaff; // the first thing to do
    }
    m_callbacks.activeChanged();
}

void FreeBlocksTool::reset()
{
    m_selection.clear();
    m_page = -1;
    m_inStaff = false;
    m_cropping = false;
    m_insertType = Select;
    m_partsBefore.clear();
    m_action = Action::None;
    m_moved = false;
    m_guides.clear();
    if (m_editedObject >= 0) {
        m_editedObject = -1;
        emit textEditingChanged();
    }
    m_callbacks.repaint();
    emit changed();
}

void FreeBlocksTool::onNotationChanged()
{
    if (!m_active) {
        return;
    }
    // Something may have been undone
    muse::remove_if(m_selection, [this](const Item& item) { return item.isBlock ? !systemOf(item) : !objectOf(item); });
    if (m_cropping && !(selectedObject() && selectedObject()->type == PageObject::Type::Image)) {
        m_cropping = false;
    }
    if (const Score* s = score(); s && m_editedObject >= int(s->pageObjects().size())) {
        m_editedObject = -1;
        emit textEditingChanged();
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

INotationInteractionPtr FreeBlocksTool::interaction() const
{
    return m_callbacks.notation()->interaction();
}

double FreeBlocksTool::handleRadius() const
{
    return 6.0 / std::max(m_callbacks.scaling(), 0.01);
}

// ---------------------------------------------------------------------------------------------------------------------
// What is on the pages

bool FreeBlocksTool::isBlock(const System* system) const
{
    return system->page() && system->firstMeasure() && !EditFreeBlocks::isOffPage(system);
}

FreeBlocksTool::Item FreeBlocksTool::itemOf(const System* system) const
{
    return { true, system->firstMeasure()->tick().ticks() };
}

PointF FreeBlocksTool::pagePos(const PageObject& object) const
{
    const std::vector<Page*>& pages = score()->pages();
    const int index = object.page == PageObject::EVERY_PAGE ? std::max(m_page, 0) : object.page;
    return index < int(pages.size()) ? pages[index]->pos() : PointF();
}

RectF FreeBlocksTool::blockRect(const System* system) const
{
    const PointF pos = system->canvasPos();
    return RectF(pos.x(), pos.y(), system->width(), system->ldata()->bbox().height());
}

RectF FreeBlocksTool::objectRect(const PageObject& object) const
{
    return scaled(object.rect, DPMM).translated(pagePos(object));
}

RectF FreeBlocksTool::boundsOf(const Item& item) const
{
    if (const System* system = systemOf(item)) {
        return blockRect(system);
    }
    const PageObject* object = objectOf(item);
    if (!object) {
        return RectF();
    }
    const RectF r = objectRect(*object).normalized();
    if (object->rotation == 0.0 || object->isLine()) {
        return r;
    }
    double w = 0.0;
    double h = 0.0;
    for (const PointF& p : { r.topLeft(), r.topRight() }) {
        const PointF d = rotated(p, r.center(), object->rotation) - r.center();
        w = std::max(w, std::abs(d.x()));
        h = std::max(h, std::abs(d.y()));
    }
    return RectF(r.center().x() - w, r.center().y() - h, 2.0 * w, 2.0 * h);
}

RectF FreeBlocksTool::boundsOf(const std::vector<Item>& items) const
{
    RectF result;
    for (size_t i = 0; i < items.size(); ++i) {
        result = i == 0 ? boundsOf(items[i]) : united(result, boundsOf(items[i]));
    }
    return result;
}

System* FreeBlocksTool::systemOf(const Item& item) const
{
    const Score* s = score();
    if (!s || !item.isBlock) {
        return nullptr;
    }
    for (System* system : s->systems()) {
        if (isBlock(system) && itemOf(system) == item) {
            return system;
        }
    }
    return nullptr;
}

const PageObject* FreeBlocksTool::objectOf(const Item& item) const
{
    const Score* s = score();
    return s && !item.isBlock && item.id >= 0 && item.id < int(s->pageObjects().size()) ? &s->pageObjects()[item.id] : nullptr;
}

System* FreeBlocksTool::selectedSystem() const
{
    return m_selection.size() == 1 ? systemOf(m_selection.front()) : nullptr;
}

const PageObject* FreeBlocksTool::selectedObject() const
{
    return m_selection.size() == 1 ? objectOf(m_selection.front()) : nullptr;
}

//! In their order from the back to the front
std::vector<int> FreeBlocksTool::selectedObjects() const
{
    std::vector<int> result;
    for (const Item& item : m_selection) {
        if (objectOf(item)) {
            result.push_back(item.id);
        }
    }
    std::sort(result.begin(), result.end());
    return result;
}

std::vector<System*> FreeBlocksTool::selectedSystems() const
{
    std::vector<System*> result;
    for (const Item& item : m_selection) {
        if (System* system = systemOf(item)) {
            result.push_back(system);
        }
    }
    return result;
}

bool FreeBlocksTool::isSelected(const Item& item) const
{
    return std::find(m_selection.begin(), m_selection.end(), item) != m_selection.end();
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

//! inside: also in a shape that is not filled
std::vector<int> FreeBlocksTool::objectsAt(const PointF& pos, bool behind, bool inside) const
{
    const Score* s = score();
    const Page* page = pageAt(pos);
    std::vector<int> result;
    if (!s) {
        return result;
    }
    const int pageIndex = page ? int(s->pageIdx(page)) : -1;
    const double reach = handleRadius();
    for (int i = int(s->pageObjects().size()) - 1; i >= 0; --i) {
        const PageObject& object = s->pageObjects()[i];
        if (object.behind != behind || object.page >= int(s->pages().size()) || object.type == PageObject::Type::Background
            || (object.page == PageObject::EVERY_PAGE && pageIndex < 0)) {
            continue;
        }

        const RectF line = objectRect(object);
        auto isNear = [&](const std::vector<PointF>& points, const PointF& origin, const PointF& p, bool closed) {
            for (size_t k = 1; k < points.size() + (closed ? 1 : 0); ++k) {
                if (distanceToSegment(p, origin + points[k - 1], origin + points[k % points.size()]) <= reach + object.lineWidth * DPMM / 2) {
                    return true;
                }
            }
            return false;
        };

        if (object.isLine()) {
            if (isNear(rendering::score::linePoints(object.shape, PointF(line.width(), line.height())), line.topLeft(), pos, false)) {
                result.push_back(i);
            }
            continue;
        }

        const PointF p = rotated(pos, line.center(), -object.rotation);
        if (!line.padded(reach).contains(p)) {
            continue;
        }
        if (object.type == PageObject::Type::Text || object.type == PageObject::Type::Image || inside) {
            result.push_back(i);
            continue;
        }
        if (object.type == PageObject::Type::Pen) {
            std::vector<PointF> points;
            for (const PointF& pen : object.points) {
                points.emplace_back(pen.x() * line.width(), pen.y() * line.height());
            }
            if (isNear(points, line.topLeft(), p, false)) {
                result.push_back(i);
            }
            continue;
        }
        for (const rendering::score::ShapeContour& contour : rendering::score::shapeContours(object.shape, line.width(), line.height())) {
            if ((contour.closed && (object.fill.alpha() > 0 || !object.text.empty()) && isInside(p - line.topLeft(), contour.points))
                || isNear(contour.points, line.topLeft(), p, contour.closed)) {
                result.push_back(i);
                break;
            }
        }
    }
    return result;
}

int FreeBlocksTool::objectAt(const PointF& pos, bool behind, bool inside) const
{
    const std::vector<int> objects = objectsAt(pos, behind, inside);
    return objects.empty() ? -1 : objects.front();
}

bool FreeBlocksTool::isObjectAt(const PointF& pos, bool behindMusic, bool onStaff) const
{
    const Score* s = score();
    if (!s || m_callbacks.notation()->viewMode() != ViewMode::PAGE) {
        return false;
    }
    const int index = objectAt(pos, behindMusic);
    return index >= 0 && (!onStaff || s->pageObjects()[index].type == PageObject::Type::Image);
}

bool FreeBlocksTool::isOnStaffLines(const System* system, const PointF& pos) const
{
    const PointF p = pos - system->canvasPos();
    return std::any_of(system->staves().begin(), system->staves().end(), [&](const SysStaff* staff) {
        const double margin = system->spatium();
        return staff->show() && staff->bbox().adjusted(-margin, -margin, margin, margin).contains(p);
    });
}

//! A picture behind the music can be taken around the lines of a staff, not only out of its block
std::vector<FreeBlocksTool::Item> FreeBlocksTool::itemsAt(const PointF& pos) const
{
    std::vector<Item> items;
    for (int i : objectsAt(pos, false)) {
        items.push_back({ false, i });
    }
    const System* system = systemAt(pos);
    const bool blockFirst = system && isOnStaffLines(system, pos);
    if (blockFirst) {
        items.push_back(itemOf(system));
    }
    for (int i : objectsAt(pos, true)) {
        items.push_back({ false, i });
    }
    if (system && !blockFirst) {
        items.push_back(itemOf(system));
    }
    return items;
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
    const int index = pageIndex();
    return index >= 0 && index < int(s->pages().size()) ? s->pages()[index] : s->pages().back();
}

int FreeBlocksTool::pageIndex() const
{
    const Score* s = score();
    if (!s || s->pages().empty()) {
        return 0;
    }
    for (const Item& item : m_selection) {
        if (const System* system = systemOf(item)) {
            return int(s->pageIdx(system->page()));
        }
        if (const PageObject* object = objectOf(item); object && object->page != PageObject::EVERY_PAGE) {
            return std::min(object->page, int(s->pages().size()) - 1);
        }
    }
    return std::clamp(m_page, 0, int(s->pages().size()) - 1);
}

//! A line: its ends. A block: the sides. The others: from the top left clockwise, and the one that rotates
std::vector<PointF> FreeBlocksTool::handles() const
{
    if (const System* system = selectedSystem()) {
        const RectF r = blockRect(system);
        return { PointF(r.left(), r.center().y()), PointF(r.right(), r.center().y()) };
    }
    const PageObject* object = selectedObject();
    if (!object || m_editedObject >= 0) {
        return {};
    }
    const RectF r = objectRect(*object);
    if (object->isLine()) {
        return { r.topLeft(), endOf(r) };
    }
    const PointF c = r.center();
    std::vector<PointF> points { r.topLeft(), PointF(c.x(), r.top()), r.topRight(), PointF(r.right(), c.y()), r.bottomRight(),
                                 PointF(c.x(), r.bottom()), r.bottomLeft(), PointF(r.left(), c.y()),
                                 PointF(c.x(), r.top() - 4.0 * handleRadius()) };
    if (m_cropping) {
        points.pop_back();
    }
    for (PointF& p : points) {
        p = rotated(p, c, object->rotation);
    }
    return points;
}

// ---------------------------------------------------------------------------------------------------------------------
// Selection, groups, order

std::vector<FreeBlocksTool::Item> FreeBlocksTool::withGroups(const std::vector<Item>& items) const
{
    std::vector<Item> result = items;
    std::set<int> groups;
    for (const Item& item : items) {
        const System* system = systemOf(item);
        const PageObject* object = objectOf(item);
        groups.insert(system ? EditFreeBlocks::blockOf(system).group : object ? object->group : 0);
    }
    groups.erase(0);
    if (groups.empty()) {
        return result;
    }

    auto add = [&result](const Item& item) {
        if (std::find(result.begin(), result.end(), item) == result.end()) {
            result.push_back(item);
        }
    };
    const Score* s = score();
    for (const System* system : s->systems()) {
        if (isBlock(system) && groups.count(EditFreeBlocks::blockOf(system).group)) {
            add(itemOf(system));
        }
    }
    for (int i = 0; i < int(s->pageObjects().size()); ++i) {
        if (groups.count(s->pageObjects()[i].group)) {
            add({ false, i });
        }
    }
    return result;
}

void FreeBlocksTool::select(const std::vector<Item>& items)
{
    m_partsBefore.clear();
    m_cropping = m_cropping && items == m_selection;
    m_selection = items;
    m_callbacks.repaint();
    emit changed();
}

void FreeBlocksTool::selectBlock(const Fraction& tick)
{
    if (tick < Fraction(0, 1)) {
        select({});
    } else {
        select({ { true, tick.ticks() } });
    }
}

void FreeBlocksTool::selectObject(int index)
{
    select({ { false, index } });
}

int FreeBlocksTool::selectionCount() const
{
    return m_active ? int(m_selection.size()) : 0;
}

int FreeBlocksTool::nextGroup() const
{
    int newest = 0;
    for (const PageObject& object : score()->pageObjects()) {
        newest = std::max(newest, object.group);
    }
    for (const System* system : score()->systems()) {
        if (system->first()) {
            newest = std::max(newest, EditFreeBlocks::blockOf(system).group);
        }
    }
    return newest + 1;
}

bool FreeBlocksTool::canGroup() const
{
    return selectionCount() > 1;
}

bool FreeBlocksTool::canUngroup() const
{
    return std::any_of(m_selection.begin(), m_selection.end(), [this](const Item& item) {
        const System* system = systemOf(item);
        const PageObject* object = objectOf(item);
        return (system && EditFreeBlocks::blockOf(system).group) || (object && object->group);
    });
}

void FreeBlocksTool::group()
{
    if (!canGroup()) {
        return;
    }
    OneUndoStep step(m_callbacks.notation());
    const int id = nextGroup();
    std::vector<PageObject> objects = score()->pageObjects();
    const std::vector<int> selected = selectedObjects();
    for (int i : selected) {
        objects[i].group = id;
    }
    if (!selected.empty()) {
        setObjects(objects);
    }
    for (const Item& item : std::vector<Item>(m_selection)) {
        if (const System* system = systemOf(item)) {
            interaction()->setFreeBlockGroup(system, id);
        }
    }
    emit changed();
}

void FreeBlocksTool::ungroup()
{
    if (!canUngroup()) {
        return;
    }
    OneUndoStep step(m_callbacks.notation());
    std::vector<PageObject> objects = score()->pageObjects();
    const std::vector<int> selected = selectedObjects();
    for (int i : selected) {
        objects[i].group = 0;
    }
    if (!selected.empty()) {
        setObjects(objects);
    }
    for (const Item& item : std::vector<Item>(m_selection)) {
        const System* system = systemOf(item);
        if (system && EditFreeBlocks::blockOf(system).group) {
            interaction()->setFreeBlockGroup(system, 0);
        }
    }
    emit changed();
}

void FreeBlocksTool::selectAll()
{
    const Page* page = currentPage();
    if (!page) {
        return;
    }
    std::vector<Item> items;
    for (const System* system : page->systems()) {
        if (isBlock(system)) {
            items.push_back(itemOf(system));
        }
    }
    const int index = int(score()->pageIdx(page));
    const std::vector<PageObject>& objects = score()->pageObjects();
    for (int i = 0; i < int(objects.size()); ++i) {
        if (objects[i].page == index && objects[i].type != PageObject::Type::Background) {
            items.push_back({ false, i });
        }
    }
    select(items);
}

void FreeBlocksTool::align(const QString& where)
{
    // The things of a group stay as they are
    std::vector<std::vector<Item> > units;
    std::vector<Item> left = m_selection;
    while (!left.empty()) {
        const std::vector<Item> unit = withGroups({ left.front() });
        units.push_back(unit);
        muse::remove_if(left, [&unit](const Item& item) { return std::find(unit.begin(), unit.end(), item) != unit.end(); });
    }
    const Page* page = currentPage();
    if (units.empty() || !page) {
        return;
    }

    std::vector<RectF> bounds;
    for (const std::vector<Item>& unit : units) {
        bounds.push_back(boundsOf(unit));
    }
    const bool toPage = units.size() == 1;
    const RectF target = toPage ? RectF(page->pos().x() + page->lm(), page->pos().y() + page->tm(),
                                        page->width() - page->lm() - page->rm(), page->height() - page->tm() - page->bm())
                         : boundsOf(m_selection);
    const PointF center = toPage ? page->pos() + PointF(page->width() * 0.5, page->height() * 0.5) : target.center();

    std::vector<PointF> offsets(units.size());
    if (where == "horizontally" || where == "vertically") {
        if (units.size() < 3) {
            return;
        }
        const bool horizontal = where == "horizontally";
        std::vector<size_t> order(units.size());
        double used = 0.0;
        for (size_t i = 0; i < order.size(); ++i) {
            order[i] = i;
            used += horizontal ? bounds[i].width() : bounds[i].height();
        }
        std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
            return horizontal ? bounds[a].center().x() < bounds[b].center().x() : bounds[a].center().y() < bounds[b].center().y();
        });
        const double gap = ((horizontal ? target.width() : target.height()) - used) / double(units.size() - 1);
        double at = horizontal ? target.left() : target.top();
        for (size_t i : order) {
            offsets[i] = horizontal ? PointF(at - bounds[i].left(), 0.0) : PointF(0.0, at - bounds[i].top());
            at += gap + (horizontal ? bounds[i].width() : bounds[i].height());
        }
    } else {
        for (size_t i = 0; i < units.size(); ++i) {
            const RectF& r = bounds[i];
            offsets[i] = where == "left" ? PointF(target.left() - r.left(), 0.0)
                         : where == "center" ? PointF(center.x() - r.center().x(), 0.0)
                         : where == "right" ? PointF(target.right() - r.right(), 0.0)
                         : where == "top" ? PointF(0.0, target.top() - r.top())
                         : where == "middle" ? PointF(0.0, center.y() - r.center().y())
                         : PointF(0.0, target.bottom() - r.bottom());
        }
    }

    std::vector<std::pair<Item, PointF> > moves;
    for (size_t i = 0; i < units.size(); ++i) {
        for (const Item& item : units[i]) {
            moves.emplace_back(item, offsets[i]);
        }
    }
    moveItems(moves);
}

void FreeBlocksTool::changeOrder(const QString& where)
{
    const std::vector<int> selected = selectedObjects();
    if (selected.empty()) {
        return;
    }
    const std::vector<PageObject>& before = score()->pageObjects();
    auto isMoved = [&selected](int i) { return std::binary_search(selected.begin(), selected.end(), i); };

    std::vector<int> order;
    for (int i = 0; i < int(before.size()); ++i) {
        order.push_back(i);
    }
    auto sees = [&before](int a, int b) { // only what is on the same page and layer changes something
        return before[a].type != PageObject::Type::Background && before[a].behind == before[b].behind
               && (before[a].page == before[b].page || before[a].page == PageObject::EVERY_PAGE || before[b].page == PageObject::EVERY_PAGE);
    };
    if (where == "front") {
        std::stable_partition(order.begin(), order.end(), [&](int i) { return !isMoved(i); });
    } else if (where == "back") {
        std::stable_partition(order.begin(), order.end(), isMoved);
    } else if (where == "forward") {
        for (int i = int(order.size()) - 1; i >= 0; --i) {
            if (!isMoved(order[i])) {
                continue;
            }
            size_t to = size_t(i) + 1;
            while (to < order.size() && !isMoved(order[to]) && !sees(order[to], order[i])) {
                ++to;
            }
            if (to < order.size() && !isMoved(order[to])) {
                std::rotate(order.begin() + i, order.begin() + i + 1, order.begin() + to + 1);
            }
        }
    } else {
        for (int i = 0; i < int(order.size()); ++i) {
            if (!isMoved(order[i])) {
                continue;
            }
            int to = i - 1;
            while (to >= 0 && !isMoved(order[to]) && !sees(order[to], order[i])) {
                --to;
            }
            if (to >= 0 && !isMoved(order[to])) {
                std::rotate(order.begin() + to, order.begin() + i, order.begin() + i + 1);
            }
        }
    }

    std::vector<PageObject> objects;
    std::vector<Item> selection;
    for (int i : order) {
        if (isMoved(i)) {
            selection.push_back({ false, int(objects.size()) });
        }
        objects.push_back(before[i]);
    }
    for (const Item& item : m_selection) {
        if (item.isBlock) {
            selection.push_back(item);
        }
    }
    setObjects(objects);
    select(selection);
}

// ---------------------------------------------------------------------------------------------------------------------
// Copy and paste

bool FreeBlocksTool::canPaste() const
{
    const QMimeData* data = QGuiApplication::clipboard()->mimeData();
    return data && (data->hasFormat(CLIPBOARD_TYPE) || data->hasImage() || data->hasText());
}

void FreeBlocksTool::copy()
{
    if (m_selection.empty()) {
        return;
    }
    s_clipboard = {};
    s_clipboard.page = pageIndex();
    for (int i : selectedObjects()) {
        s_clipboard.objects.push_back(score()->pageObjects()[i]);
    }
    for (const Item& item : m_selection) {
        if (const System* system = systemOf(item)) {
            s_clipboard.blocks.push_back(interaction()->copyFreeBlock(system));
        }
    }
    // Something copied later in another place is the one to paste
    QMimeData* data = new QMimeData();
    data->setData(CLIPBOARD_TYPE, "1");
    QGuiApplication::clipboard()->setMimeData(data);
    emit changed();
}

void FreeBlocksTool::cut()
{
    copy();
    removeSelection();
}

void FreeBlocksTool::paste()
{
    const QMimeData* data = QGuiApplication::clipboard()->mimeData();
    const Page* page = currentPage();
    if (!data || !page) {
        return;
    }

    if (!data->hasFormat(CLIPBOARD_TYPE)) {
        if (data->hasImage()) {
            QByteArray png;
            QBuffer buffer(&png);
            buffer.open(QIODevice::WriteOnly);
            QImage image = qvariant_cast<QImage>(data->imageData());
            if (std::max(image.width(), image.height()) > MAX_IMAGE_SIZE) {
                image = image.scaled(MAX_IMAGE_SIZE, MAX_IMAGE_SIZE, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            }
            image.save(&buffer, "PNG");
            addImage(ByteArray::fromQByteArray(png));
        } else if (data->hasText() && !data->text().trimmed().isEmpty()) {
            PageObject object;
            object.type = PageObject::Type::Text;
            object.page = int(score()->pageIdx(page));
            for (const QString& line : data->text().trimmed().left(20000).split('\n')) {
                PageText::Run run = m_runStyle;
                run.text = String::fromQString(line);
                object.text.paragraphs.push_back({ m_align, { run } });
            }
            object.rect = RectF(page->width() / DPMM * 0.25, page->height() / DPMM * 0.25, page->width() / DPMM * 0.5, 8.0);
            object.rect.setHeight(std::max(8.0, rendering::score::layoutPageText(object.text, object.rect.width() * DPMM, 1).height / DPMM));
            addObject(object);
        }
        return;
    }

    OneUndoStep step(m_callbacks.notation());
    const int index = int(score()->pageIdx(page));
    const double offset = index == s_clipboard.page ? DUPLICATE_OFFSET_MM : 0.0;
    std::map<int, int> groups { { 0, 0 } };
    int newGroup = nextGroup();
    auto groupOf = [&](int old) {
        if (!groups.count(old)) {
            groups[old] = newGroup++;
        }
        return groups[old];
    };

    std::vector<const Measure*> blocks;
    for (FreeBlockCopy copy : s_clipboard.blocks) {
        copy.block.pos += PointF(offset, offset);
        copy.block.group = groupOf(copy.block.group);
        const Fraction tick = interaction()->pasteFreeBlock(score()->pages()[index], copy);
        if (tick >= Fraction(0, 1)) {
            blocks.push_back(score()->tick2measure(tick));
        }
    }

    std::vector<Item> selection;
    std::vector<PageObject> objects = score()->pageObjects();
    for (PageObject object : s_clipboard.objects) {
        object.rect.translate(offset, offset);
        object.group = groupOf(object.group);
        if (object.page != PageObject::EVERY_PAGE) {
            object.page = index;
        }
        selection.push_back({ false, int(objects.size()) });
        objects.push_back(object);
    }
    if (!s_clipboard.objects.empty()) {
        setObjects(objects);
    }
    for (const Measure* m : blocks) {
        selection.push_back({ true, m->tick().ticks() });
    }

    // The next one goes a bit further
    s_clipboard.page = index;
    for (PageObject& object : s_clipboard.objects) {
        object.rect.translate(offset, offset);
    }
    for (FreeBlockCopy& copy : s_clipboard.blocks) {
        copy.block.pos += PointF(offset, offset);
    }
    m_insertType = Select;
    m_page = index;
    select(selection);
}

void FreeBlocksTool::duplicateSelection()
{
    if (const System* system = selectedSystem()) {
        const PointF pos = (blockRect(system).topLeft() - system->page()->pos()) / DPMM;
        const double height = blockRect(system).height() / DPMM;
        selectBlock(interaction()->duplicateFreeBlock(system, PointF(pos.x(), pos.y() + height + 2.0 * DUPLICATE_OFFSET_MM)));
        return;
    }
    copy();
    paste();
}

void FreeBlocksTool::removeSelection()
{
    if (m_selection.empty()) {
        return;
    }
    OneUndoStep step(m_callbacks.notation());
    m_page = pageIndex();

    const std::vector<int> selected = selectedObjects();
    std::vector<const Measure*> blocks;
    for (const System* system : selectedSystems()) {
        blocks.push_back(system->firstMeasure());
    }
    m_selection.clear();

    if (!selected.empty()) {
        std::vector<PageObject> objects = score()->pageObjects();
        for (auto it = selected.rbegin(); it != selected.rend(); ++it) {
            objects.erase(objects.begin() + *it);
        }
        setObjects(objects);
    }
    for (const Measure* m : blocks) {
        if (m->system()) {
            interaction()->removeFreeBlock(m->system());
        }
    }
    select({});
}

// ---------------------------------------------------------------------------------------------------------------------
// The selected block

bool FreeBlocksTool::hasBlock() const
{
    return m_active && selectedSystem();
}

bool FreeBlocksTool::blockFreeTime() const
{
    const System* system = selectedSystem();
    return system && EditFreeBlocks::blockOf(system).freeTime;
}

void FreeBlocksTool::setBlockFreeTime(bool freeTime)
{
    const System* system = selectedSystem();
    if (system && freeTime != blockFreeTime()) {
        interaction()->setFreeBlockTime(system, freeTime);
    }
}

QVariantList FreeBlocksTool::blockParts() const
{
    QVariantList result;
    const System* system = selectedSystem();
    if (!system) {
        return result;
    }
    const String parts = EditFreeBlocks::blockOf(system).parts;
    const StringList ids = parts.split(u',');
    for (const Part* part : score()->parts()) {
        const String id = String::number(size_t(part->id().toUint64()));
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
    interaction()->setFreeBlockParts(system, String::fromQString(ids.join(',')));
}

QVariantList FreeBlocksTool::blockMeters() const
{
    QVariantList result;
    const System* system = selectedSystem();
    const Measure* measure = system ? system->firstMeasure() : nullptr;
    if (!measure || blockFreeTime()) {
        return result;
    }
    for (const QVariant& item : blockParts()) {
        const QVariantMap map = item.toMap();
        const Part* part = map["shown"].toBool() ? partById(map["id"].toString()) : nullptr;
        if (!part || part->nstaves() == 0) {
            continue;
        }
        const Fraction sig = part->staff(0)->meterSig(measure);
        result << QVariantMap {
            { "id", map["id"] },
            { "name", map["name"] },
            { "numerator", sig.numerator() },
            { "denominator", sig.denominator() },
            { "own", !sig.identical(measure->timesig()) }
        };
    }
    return result;
}

const Part* FreeBlocksTool::partById(const QString& id) const
{
    for (const Part* part : score()->parts()) {
        if (QString::number(part->id().toUint64()) == id) {
            return part;
        }
    }
    return nullptr;
}

void FreeBlocksTool::changeBlockMeter(const QString& partId, const Fraction& sig)
{
    const System* system = selectedSystem();
    if (!system || !system->firstMeasure() || !partById(partId)) {
        return;
    }
    const Fraction tick = system->firstMeasure()->tick();

    // From 4/4 to 7/8 there are other meters on the way: only the last one is a change of the music
    INotationUndoStackPtr stack = m_callbacks.notation()->undoStack();
    if (m_meterChange.undoIndex > 0 && m_meterChange.undoIndex == stack->currentStateIndex()
        && m_meterChange.partId == partId && m_meterChange.tick == tick
        && stack->topMostUndoActionName() == TranslatableString("undoableAction", "Meter of an instrument")) {
        stack->undo(nullptr);
        system = selectedSystem();
    }
    m_meterChange = MeterChange();

    const Part* part = system ? partById(partId) : nullptr;
    if (!part) {
        emit changed();
        return;
    }
    const size_t undoIndex = stack->currentStateIndex();

    std::vector<staff_idx_t> staves;
    for (const Staff* staff : part->staves()) {
        staves.push_back(staff->idx());
    }
    interaction()->setFreeBlockMeter(system, staves, sig);
    if (stack->currentStateIndex() == undoIndex + 1) {
        m_meterChange = { partId, tick, undoIndex + 1 };
    }
    emit changed();
}

void FreeBlocksTool::setBlockMeter(const QString& partId, int numerator, int denominator)
{
    changeBlockMeter(partId, Fraction(std::clamp(numerator, 1, 63), std::clamp(denominator, 1, 64)));
}

void FreeBlocksTool::resetBlockMeter(const QString& partId)
{
    changeBlockMeter(partId, Fraction(0, 1));
}

void FreeBlocksTool::openMeters()
{
    emit metersRequested();
}

void FreeBlocksTool::selectInstruments()
{
    m_partsBefore = partIds();
    m_callbacks.selectInstruments();
}

void FreeBlocksTool::addMeasures(int count)
{
    if (const System* system = selectedSystem()) {
        interaction()->addMeasuresToFreeBlock(system, std::clamp(count, 1, 999));
        emit changed();
    }
}

void FreeBlocksTool::writeMusic()
{
    if (selectedSystem()) {
        setActive(false);
        m_inStaff = true;
    }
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
    interaction()->setFreeBlockParts(system, String::fromQString(shown.join(',')));
}

//! Like the last block. Always a list, so that the instruments added later do not appear in the blocks already made
String FreeBlocksTool::partsOfNewBlock() const
{
    const Score* s = score();
    for (auto it = s->systems().rbegin(); it != s->systems().rend(); ++it) {
        if (isBlock(*it)) {
            const String parts = EditFreeBlocks::blockOf(*it).parts;
            if (!parts.isEmpty()) {
                return parts;
            }
            break;
        }
    }
    return String::fromQString(partIds().join(','));
}

// ---------------------------------------------------------------------------------------------------------------------
// The style of the objects

QVariantList FreeBlocksTool::shapes(const QString& category) const
{
    QVariantList result;
    for (const rendering::score::ShapeName& shape : rendering::score::pageObjectShapeNames()) {
        if (category == shape.category) {
            result << QString::fromUtf16(shape.id);
        }
    }
    return result;
}

int FreeBlocksTool::insertType() const
{
    return m_insertType;
}

void FreeBlocksTool::setInsertType(int type)
{
    if (type < Select || type > Freehand) {
        return;
    }
    finishTextEditing();
    m_insertType = InsertType(type);
    select({});
}

QString FreeBlocksTool::insertShape() const
{
    return m_insertShape;
}

void FreeBlocksTool::chooseShape(const QString& shape)
{
    if (shape.startsWith("line:")) {
        const QStringList parts = shape.split(':');
        apply(m_style, "startHead", parts.value(2).toInt());
        apply(m_style, "endHead", parts.value(3).toInt());
    }
    m_insertShape = shape;
    setInsertType(shape.startsWith("line:") ? Line : Shape);
}

bool FreeBlocksTool::hasObject() const
{
    return m_active && !selectedObjects().empty();
}

QVariantMap FreeBlocksTool::textStyle(const PageText::Run& run, int align, int verticalAlign) const
{
    return {
        { "font", run.font.toQString() },
        { "size", run.size },
        { "bold", run.bold },
        { "italic", run.italic },
        { "underline", run.underline },
        { "strike", run.strike },
        { "textColor", run.color.toQColor() },
        { "align", align },
        { "verticalAlign", verticalAlign }
    };
}

QVariantMap FreeBlocksTool::object() const
{
    const std::vector<int> selected = selectedObjects();
    const PageObject& object = selected.empty() ? m_style : score()->pageObjects()[selected.front()];

    int type = m_insertType;
    if (!selected.empty()) {
        switch (object.type) {
        case PageObject::Type::Text: type = Text;
            break;
        case PageObject::Type::Shape: type = Shape;
            break;
        case PageObject::Type::Line: type = Line;
            break;
        case PageObject::Type::Pen: type = Freehand;
            break;
        case PageObject::Type::Image:
        case PageObject::Type::Background: type = Select;
            break;
        }
    }

    QVariantMap result;
    if (m_editedObject >= 0 && m_document) {
        QTextCursor cursor(m_document);
        cursor.setPosition(std::min(m_textStart + (m_textEnd > m_textStart ? 1 : 0), m_document->characterCount() - 1));
        QTextCharFormat format = cursor.block().length() > 1 ? cursor.charFormat() : cursor.blockCharFormat();
        if (m_nextFormatPos == m_textStart) {
            format.merge(m_nextFormat);
        }
        const Qt::Alignment align = cursor.blockFormat().alignment();
        result = textStyle(fromFormat(format), align & Qt::AlignHCenter ? 1 : align & Qt::AlignRight ? 2 : 0, object.text.verticalAlign);
    } else if (!selected.empty() && !object.text.paragraphs.empty()) {
        result = textStyle(object.text.paragraphs.front().runs.front(), object.text.paragraphs.front().align, object.text.verticalAlign);
    } else {
        const bool inShape = object.type == PageObject::Type::Shape && !selected.empty();
        result = textStyle(runStyleFor(object), inShape ? 1 : m_align, inShape ? 1 : 0);
    }

    auto colorOf = [](const Color& color) { return color.alpha() > 0 ? QVariant(color.toQColor()) : QVariant(QColor(Qt::transparent)); };
    result.insert({
            { "type", type },
            { "image", !selected.empty() && object.type == PageObject::Type::Image },
            { "shape", object.shape.toQString() },
            { "hasText", !selected.empty() && !object.text.empty() },
            { "color", colorOf(object.color) },
            { "filled", object.fill.alpha() > 0 },
            { "fill", colorOf(object.fill) },
            { "gradient", object.fillEnd.alpha() > 0 },
            { "fillEnd", colorOf(object.fillEnd) },
            { "gradientAngle", object.gradientAngle },
            { "lineWidth", object.lineWidth },
            { "dash", object.dash },
            { "startHead", int(object.startHead) },
            { "endHead", int(object.endHead) },
            { "opacity", object.opacity },
            { "cropped", object.crop != RectF(0.0, 0.0, 1.0, 1.0) },
            { "shadow", object.shadow },
            { "rotation", object.rotation },
            { "behind", object.behind },
            { "everyPage", object.page == PageObject::EVERY_PAGE }
        });
    return result;
}

static bool applyToRun(PageText::Run& run, const QString& key, const QVariant& value)
{
    if (key == "font") {
        run.font = String::fromQString(value.toString());
    } else if (key == "size") {
        run.size = std::clamp(value.toDouble(), 2.0, 400.0);
    } else if (key == "bold") {
        run.bold = value.toBool();
    } else if (key == "italic") {
        run.italic = value.toBool();
    } else if (key == "underline") {
        run.underline = value.toBool();
    } else if (key == "strike") {
        run.strike = value.toBool();
    } else if (key == "textColor") {
        run.color = toColor(value);
    } else {
        return false;
    }
    return true;
}

//! The style of the first letters of an object: they must be readable on its fill
PageText::Run FreeBlocksTool::runStyleFor(const PageObject& object) const
{
    PageText::Run run = m_runStyle;
    if (object.type != PageObject::Type::Shape || object.fill.alpha() < 128) {
        return run;
    }
    auto luminance = [](const Color& c) {
        return (0.299 * c.red() + 0.587 * c.green() + 0.114 * c.blue()) / 255.0;
    };
    double fill = luminance(object.fill);
    if (object.fillEnd.alpha() >= 128) {
        fill = (fill + luminance(object.fillEnd)) / 2;
    }
    if (std::abs(fill - luminance(run.color)) < 0.4) {
        run.color = fill < 0.6 ? Color::WHITE : Color::BLACK;
    }
    return run;
}

void FreeBlocksTool::apply(PageObject& object, const QString& key, const QVariant& value) const
{
    if (key == "color") {
        object.color = toColor(value);
    } else if (key == "fill") {
        object.fill = toColor(value);
    } else if (key == "fillEnd") {
        object.fillEnd = toColor(value);
    } else if (key == "gradientAngle") {
        object.gradientAngle = value.toDouble();
    } else if (key == "lineWidth") {
        object.lineWidth = std::clamp(value.toDouble(), 0.01, 50.0);
    } else if (key == "dash") {
        object.dash = std::clamp(value.toInt(), 0, 3);
    } else if (key == "startHead" || key == "endHead") {
        (key == "endHead" ? object.endHead : object.startHead)
            = PageObject::ArrowHead(std::clamp(value.toInt(), 0, int(PageObject::ArrowHead::Bar)));
    } else if (key == "opacity") {
        object.opacity = std::clamp(value.toDouble(), 0.05, 1.0);
    } else if (key == "shadow") {
        object.shadow = value.toBool();
    } else if (key == "rotation") {
        object.rotation = object.isLine() ? 0.0 : std::fmod(value.toDouble() + 360.0, 360.0);
    } else if (key == "behind") {
        object.behind = value.toBool();
    } else if (key == "everyPage") {
        object.page = value.toBool() ? PageObject::EVERY_PAGE : pageIndex();
    } else if (key == "shape") {
        if (object.type == PageObject::Type::Shape) {
            object.shape = String::fromQString(value.toString());
        } else if (object.isLine() && value.toString().startsWith("line:")) {
            const QStringList parts = value.toString().split(':');
            object.shape = String::fromQString(parts.value(1));
            apply(object, "startHead", parts.value(2));
            apply(object, "endHead", parts.value(3));
        }
    } else if (key == "verticalAlign") {
        object.text.verticalAlign = std::clamp(value.toInt(), 0, 2);
    } else {
        for (PageText::Paragraph& paragraph : object.text.paragraphs) {
            if (key == "align") {
                paragraph.align = std::clamp(value.toInt(), 0, 2);
            }
            for (PageText::Run& run : paragraph.runs) {
                applyToRun(run, key, value);
            }
        }
    }
}

void FreeBlocksTool::setObjectProperty(const QString& key, const QVariant& value)
{
    setObjectProperties({ { key, value } });
}

void FreeBlocksTool::setObjectProperties(const QVariantMap& values)
{
    static const QStringList FOR_THE_NEXT { "color", "fill", "fillEnd", "gradientAngle", "lineWidth", "dash", "startHead", "endHead",
                                            "opacity", "shadow" };
    static const QStringList OF_THE_TEXT { "font", "size", "bold", "italic", "underline", "strike", "textColor", "align" };

    const std::vector<int> selected = selectedObjects();
    const Score* s = score();
    if (!s) {
        return;
    }
    std::vector<PageObject> objects = s->pageObjects();
    bool objectsChange = false;

    // White letters in a dark shape say nothing about the next text, which goes on white paper
    const PageObject* first = selectedObject();
    const bool isTextOfShape = first && first->type == PageObject::Type::Shape;

    for (auto it = values.begin(); it != values.end(); ++it) {
        if (FOR_THE_NEXT.contains(it.key())) {
            apply(m_style, it.key(), it.value());
        } else if (it.key() == "align") {
            m_align = it.value().toInt();
        } else if (it.key() != "textColor" || !isTextOfShape) {
            applyToRun(m_runStyle, it.key(), it.value());
        }

        if (m_editedObject >= 0 && OF_THE_TEXT.contains(it.key())) {
            formatText(it.key(), it.value());
            continue;
        }
        for (int i : selected) {
            apply(objects[i], it.key(), it.value());
            objectsChange = true;
        }
    }
    if (objectsChange) {
        setObjects(objects);
    }
    emit changed();
    if (m_editedObject >= 0) {
        emit textFocusRequested();
    }
}

void FreeBlocksTool::setObjects(const std::vector<PageObject>& objects)
{
    interaction()->setPageObjects(objects);
    m_callbacks.repaint();
}

void FreeBlocksTool::addObject(const PageObject& object)
{
    std::vector<PageObject> objects = score()->pageObjects();
    objects.push_back(object);
    setObjects(objects);
    m_insertType = Select;
    selectObject(int(objects.size()) - 1);
}

//! As it is, or smaller, upright (the photos of a phone are often turned) and in a format that is always known
ByteArray FreeBlocksTool::loadImage(const QString& path) const
{
    QFile file(path);
    QByteArray data;
    if (file.open(QIODevice::ReadOnly)) {
        data = file.readAll();
    }
    QBuffer source(&data);
    source.open(QIODevice::ReadOnly);
    QImageReader reader(&source);
    reader.setDecideFormatFromContent(true);
    reader.setAutoTransform(true);

    // Already smaller when it is read: a photo of 100 megapixels would need more memory than it is allowed to
    const QSize size = reader.size();
    const bool isLarge = std::max(size.width(), size.height()) > MAX_IMAGE_SIZE;
    if (isLarge) {
        reader.setScaledSize(size.scaled(MAX_IMAGE_SIZE, MAX_IMAGE_SIZE, Qt::KeepAspectRatio));
    }
    const bool isTurned = reader.transformation() != QImageIOHandler::TransformationNone;

    QImage image = reader.read();
    if (image.isNull()) {
        LOGE() << "cannot read the image: " << reader.errorString();
        m_callbacks.showError(muse::trc("notation", "This image cannot be opened"), reader.errorString().toStdString());
        return ByteArray();
    }
    const bool isKnown = data.startsWith("\x89PNG") || data.startsWith("\xFF\xD8");
    if (isKnown && !isLarge && !isTurned && std::max(image.width(), image.height()) <= MAX_IMAGE_SIZE) {
        return ByteArray::fromQByteArray(data);
    }
    if (std::max(image.width(), image.height()) > MAX_IMAGE_SIZE) {
        image = image.scaled(MAX_IMAGE_SIZE, MAX_IMAGE_SIZE, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    QByteArray result;
    QBuffer buffer(&result);
    buffer.open(QIODevice::WriteOnly);
    if (image.hasAlphaChannel()) {
        image.save(&buffer, "PNG");
    } else {
        image.save(&buffer, "JPG", 92);
    }
    return ByteArray::fromQByteArray(result);
}

//! After the click is over: the window of the files has its own events, and what is on the page can change meanwhile
void FreeBlocksTool::selectImage(const std::function<void(const QString& path)>& onSelected)
{
    finishTextEditing();
    QTimer::singleShot(0, this, [this, onSelected]() {
        const Score* s = score();
        m_callbacks.selectImage([this, s, onSelected](const io::path_t& path) {
            QTimer::singleShot(0, this, [this, s, onSelected, path]() {
                if (s && s == score() && !path.empty()) {
                    onSelected(path.toQString());
                }
            });
        });
    });
}

void FreeBlocksTool::insertImage()
{
    selectImage([this](const QString& path) {
        addImage(loadImage(path));
    });
}

static QSize imageSize(const ByteArray& data)
{
    QByteArray bytes = data.toQByteArrayNoCopy();
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::ReadOnly);
    return QImageReader(&buffer).size();
}

void FreeBlocksTool::replaceImage()
{
    selectImage([this](const QString& path) {
        const PageObject* object = selectedObject();
        if (!object || object->type != PageObject::Type::Image) {
            return;
        }
        const ByteArray image = loadImage(path);
        if (image.empty()) {
            return;
        }
        std::vector<PageObject> objects = score()->pageObjects();
        PageObject& replaced = objects[m_selection.front().id];
        replaced.image = image;
        replaced.crop = RectF(0.0, 0.0, 1.0, 1.0);
        setProportions(replaced);
        setObjects(objects);
        emit changed();
    });
}

//! Of the picture: the width stays, and the center
void FreeBlocksTool::setProportions(PageObject& object) const
{
    const QSize size = imageSize(object.image);
    if (size.isEmpty()) {
        return;
    }
    const double height = object.rect.width() * (object.crop.height() * size.height()) / (object.crop.width() * size.width());
    object.rect = RectF(object.rect.x(), object.rect.center().y() - height / 2, object.rect.width(), height);
}

void FreeBlocksTool::restoreImageProportions()
{
    std::vector<PageObject> objects = score()->pageObjects();
    for (int i : selectedObjects()) {
        if (objects[i].type == PageObject::Type::Image) {
            setProportions(objects[i]);
        }
    }
    setObjects(objects);
}

// ---------------------------------------------------------------------------------------------------------------------
// The part of a picture that is seen

//! The rectangle of the whole picture. Everything turns around the center of the part that is seen
static PageObject wholePicture(const PageObject& object)
{
    PageObject whole = object;
    const double width = object.rect.width() / object.crop.width();
    const double height = object.rect.height() / object.crop.height();
    const RectF rect(object.rect.x() - object.crop.x() * width, object.rect.y() - object.crop.y() * height, width, height);
    const PointF center = rotated(rect.center(), object.rect.center(), object.rotation);
    whole.rect = RectF(center.x() - width / 2, center.y() - height / 2, width, height);
    whole.crop = RectF(0.0, 0.0, 1.0, 1.0);
    return whole;
}

bool FreeBlocksTool::cropping() const
{
    return m_active && m_cropping;
}

void FreeBlocksTool::setCropping(bool cropping)
{
    const PageObject* object = selectedObject();
    m_cropping = cropping && object && object->type == PageObject::Type::Image;
    m_callbacks.repaint();
    emit changed();
}

void FreeBlocksTool::removeCrop()
{
    std::vector<PageObject> objects = score()->pageObjects();
    for (int i : selectedObjects()) {
        if (objects[i].type == PageObject::Type::Image) {
            objects[i] = wholePicture(objects[i]);
        }
    }
    m_cropping = false;
    setObjects(objects);
    emit changed();
}

void FreeBlocksTool::cropTo(const PointF& pointer)
{
    const PageObject* object = selectedObject();
    if (!object) {
        return;
    }
    const RectF& crop = object->crop;
    const PointF center = m_startRect.center();
    const PointF d = rotated(object->rotation != 0.0 ? pointer : snapped(pointer), center, -object->rotation) - center;
    const double w = m_startRect.width();
    const double h = m_startRect.height();
    const RectF whole(-w / 2 - crop.x() * w / crop.width(), -h / 2 - crop.y() * h / crop.height(), w / crop.width(), h / crop.height());
    const double minWidth = std::min(DPMM, w);
    const double minHeight = std::min(DPMM, h);

    double left = -w / 2;
    double right = w / 2;
    double top = -h / 2;
    double bottom = h / 2;
    if (m_handle == 0 || m_handle == 6 || m_handle == 7) {
        left = std::max(std::min(d.x(), right - minWidth), whole.left());
    } else if (m_handle >= 2 && m_handle <= 4) {
        right = std::min(std::max(d.x(), left + minWidth), whole.right());
    }
    if (m_handle <= 2) {
        top = std::max(std::min(d.y(), bottom - minHeight), whole.top());
    } else if (m_handle >= 4 && m_handle <= 6) {
        bottom = std::min(std::max(d.y(), top + minHeight), whole.bottom());
    }

    m_crop = RectF((left - whole.left()) / whole.width(), (top - whole.top()) / whole.height(),
                   (right - left) / whole.width(), (bottom - top) / whole.height());
    const PointF newCenter = rotated(center + PointF((left + right) / 2, (top + bottom) / 2), center, object->rotation);
    m_rect = RectF(newCenter.x() - (right - left) / 2, newCenter.y() - (bottom - top) / 2, right - left, bottom - top);
}

void FreeBlocksTool::movePictureTo(const PointF& pos)
{
    const PageObject* object = selectedObject();
    if (!object) {
        return;
    }
    const RectF& crop = object->crop;
    const PointF d = rotated(pos - m_pressPos, PointF(), -object->rotation);
    m_crop = RectF(std::clamp(crop.x() - d.x() * crop.width() / m_startRect.width(), 0.0, std::max(1.0 - crop.width(), 0.0)),
                   std::clamp(crop.y() - d.y() * crop.height() / m_startRect.height(), 0.0, std::max(1.0 - crop.height(), 0.0)),
                   crop.width(), crop.height());
}

void FreeBlocksTool::addImage(const ByteArray& data)
{
    const QSize image = imageSize(data);
    const Page* page = currentPage();
    if (image.isEmpty() || !page) {
        return;
    }
    // In the middle, at most half of the page
    const double pageWidth = page->width() / DPMM;
    const double pageHeight = page->height() / DPMM;
    const double k = std::min({ pageWidth * 0.5 / image.width(), pageHeight * 0.5 / image.height(), INCH / 96.0 });

    PageObject object;
    object.type = PageObject::Type::Image;
    object.page = int(score()->pageIdx(page));
    object.color = Color(0, 0, 0, 0);
    object.image = data;
    object.rect = RectF((pageWidth - image.width() * k) / 2, (pageHeight - image.height() * k) / 2, image.width() * k, image.height() * k);
    addObject(object);
}

void FreeBlocksTool::insertPageNumber()
{
    finishTextEditing();
    const Page* page = currentPage();
    if (!page) {
        return;
    }
    OneUndoStep step(m_callbacks.notation());
    setAutomaticPageNumber(false); // or there would be two
    PageObject object;
    object.type = PageObject::Type::Text;
    object.page = PageObject::EVERY_PAGE;
    PageText::Run run = m_runStyle;
    run.size = 11.0;
    run.text = u"‹#›";
    object.text.paragraphs = { { 1, { run } } };
    object.rect = RectF(page->width() / DPMM / 2 - 15.0, page->height() / DPMM - 14.0, 30.0, 7.0);
    addObject(object);
}

// ---------------------------------------------------------------------------------------------------------------------
// The text, written on the page

bool FreeBlocksTool::textEditing() const
{
    return m_editedObject >= 0;
}

void FreeBlocksTool::startTextEditing()
{
    const PageObject* object = selectedObject();
    if (!object || !object->canHaveText() || m_editedObject >= 0) {
        return;
    }
    m_action = Action::None;
    m_undoBeforeText = m_callbacks.notation()->undoStack()->currentStateIndex();
    m_viewScale = std::max(m_callbacks.scaling(), 0.001);
    m_textScale = m_viewScale * DPI / PPI;
    m_textStart = m_textEnd = 0;
    m_nextFormatPos = -1;
    m_editedObject = m_selection.front().id;
    score()->setEditedPageObject(m_editedObject);
    m_callbacks.repaint();
    emit textEditingChanged();
}

void FreeBlocksTool::attachTextDocument(QQuickTextDocument* document)
{
    const Score* s = score();
    if (!document || !s || m_editedObject < 0 || m_editedObject >= int(s->pageObjects().size())) {
        return;
    }
    m_document = document->textDocument();
    const PageObject& object = s->pageObjects()[m_editedObject];

    PageText text = object.text;
    if (text.paragraphs.empty()) {
        PageText::Run run = runStyleFor(object);
        run.text = String();
        text.paragraphs.push_back({ object.type == PageObject::Type::Shape ? 1 : m_align, { run } });
    }

    m_document->setUndoRedoEnabled(false);
    m_document->setDocumentMargin(0.0);
    QTextCursor cursor(m_document);
    for (size_t i = 0; i < text.paragraphs.size(); ++i) {
        const PageText::Paragraph& paragraph = text.paragraphs[i];
        QTextBlockFormat block;
        block.setAlignment(paragraph.align == 1 ? Qt::AlignHCenter : paragraph.align == 2 ? Qt::AlignRight : Qt::AlignLeft);
        const QTextCharFormat first = toFormat(paragraph.runs.front());
        if (i == 0) {
            cursor.setBlockFormat(block);
            cursor.setBlockCharFormat(first);
        } else {
            cursor.insertBlock(block, first);
        }
        for (const PageText::Run& run : paragraph.runs) {
            if (!run.text.empty()) {
                cursor.insertText(run.text.toQString(), toFormat(run));
            }
        }
    }
    m_document->setUndoRedoEnabled(true);
    connect(m_document, &QTextDocument::contentsChange, this, &FreeBlocksTool::onDocumentChanged);

    if (object.text.empty()) { // otherwise it would start with the font of the program
        m_nextFormat = toFormat(text.paragraphs.front().runs.front());
        m_nextFormatPos = 0;
    }
    emit changed();
}

//! "Next format" is for what is written at its position
void FreeBlocksTool::onDocumentChanged(int position, int, int added)
{
    if (m_nextFormatPos < 0 || added <= 0 || position > m_nextFormatPos) {
        return;
    }
    const int from = m_nextFormatPos;
    const int to = position + added;
    m_nextFormatPos = -1;
    // Not while the document is changing
    QTimer::singleShot(0, this, [this, from, to, format = m_nextFormat]() {
        if (!m_document || to <= from) {
            return;
        }
        QTextCursor cursor(m_document);
        const int last = m_document->characterCount() - 1;
        cursor.setPosition(std::min(from, last));
        cursor.setPosition(std::min(to, last), QTextCursor::KeepAnchor);
        cursor.mergeCharFormat(format);
        emit changed();
    });
}

void FreeBlocksTool::setTextSelection(int start, int end)
{
    m_textStart = start;
    m_textEnd = end;
    if (start != m_nextFormatPos || end != start) {
        m_nextFormatPos = -1;
    }
    emit changed();
}

void FreeBlocksTool::formatText(const QString& key, const QVariant& value)
{
    if (!m_document) {
        return;
    }
    const int last = m_document->characterCount() - 1;
    QTextCursor cursor(m_document);
    cursor.setPosition(std::clamp(m_textStart, 0, last));
    cursor.setPosition(std::clamp(m_textEnd, 0, last), QTextCursor::KeepAnchor);

    if (key == "align") {
        QTextBlockFormat block;
        block.setAlignment(value.toInt() == 1 ? Qt::AlignHCenter : value.toInt() == 2 ? Qt::AlignRight : Qt::AlignLeft);
        cursor.mergeBlockFormat(block);
        return;
    }

    PageText::Run run;
    applyToRun(run, key, value);
    const QTextCharFormat all = toFormat(run);
    QTextCharFormat format;
    if (key == "font") {
        format.setFontFamilies(all.fontFamilies().toStringList());
    } else if (key == "size") {
        format.setProperty(QTextFormat::FontPixelSize, all.property(QTextFormat::FontPixelSize));
    } else if (key == "bold") {
        format.setFontWeight(all.fontWeight());
    } else if (key == "italic") {
        format.setFontItalic(run.italic);
    } else if (key == "underline") {
        format.setFontUnderline(run.underline);
    } else if (key == "strike") {
        format.setFontStrikeOut(run.strike);
    } else if (key == "textColor") {
        format.setForeground(all.foreground());
    }

    if (cursor.hasSelection()) {
        cursor.mergeCharFormat(format);
        return;
    }
    if (m_nextFormatPos != m_textStart) {
        m_nextFormat = QTextCharFormat();
        m_nextFormatPos = m_textStart;
    }
    m_nextFormat.merge(format);
    if (cursor.block().length() <= 1) { // an empty line has the height of its font
        cursor.mergeBlockCharFormat(format);
    }
}

QTextCharFormat FreeBlocksTool::toFormat(const PageText::Run& run) const
{
    QTextCharFormat format;
    format.setFontFamilies({ run.font.toQString() });
    format.setProperty(QTextFormat::FontPixelSize, std::max(1, int(std::lround(run.size * m_textScale))));
    // The pixels are whole: the size itself is kept apart
    format.setProperty(QTextFormat::UserProperty + 1, run.size);
    format.setFontWeight(run.bold ? QFont::Bold : QFont::Normal);
    format.setFontItalic(run.italic);
    format.setFontUnderline(run.underline);
    format.setFontStrikeOut(run.strike);
    format.setForeground(run.color.toQColor());
    return format;
}

PageText::Run FreeBlocksTool::fromFormat(const QTextCharFormat& format) const
{
    PageText::Run run;
    const QStringList families = format.fontFamilies().toStringList();
    if (!families.isEmpty()) {
        run.font = String::fromQString(families.front());
    }
    if (format.hasProperty(QTextFormat::FontPixelSize)) {
        const double pixels = format.intProperty(QTextFormat::FontPixelSize);
        const double size = format.doubleProperty(QTextFormat::UserProperty + 1);
        run.size = size > 0.0 && std::abs(std::max(1.0, std::round(size * m_textScale)) - pixels) < 0.5
                   ? size : std::round(pixels / m_textScale * 2.0) / 2.0;
    } else if (format.fontPointSize() > 0.0) { // pasted
        run.size = format.fontPointSize();
    }
    run.bold = format.fontWeight() > QFont::Medium;
    run.italic = format.fontItalic();
    run.underline = format.fontUnderline();
    run.strike = format.fontStrikeOut();
    if (format.hasProperty(QTextFormat::ForegroundBrush)) {
        run.color = Color::fromQColor(format.foreground().color());
    }
    return run;
}

PageText FreeBlocksTool::textOfDocument() const
{
    PageText text;
    for (QTextBlock block = m_document->begin(); block.isValid(); block = block.next()) {
        const Qt::Alignment align = block.blockFormat().alignment();
        PageText::Paragraph paragraph;
        paragraph.align = align & Qt::AlignHCenter ? 1 : align & Qt::AlignRight ? 2 : 0;
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const QTextFragment fragment = it.fragment();
            const QStringList lines = fragment.text().split(QChar::LineSeparator);
            for (int i = 0; i < lines.size(); ++i) {
                if (i > 0) {
                    text.paragraphs.push_back(paragraph);
                    paragraph.runs.clear();
                }
                PageText::Run run = fromFormat(fragment.charFormat());
                run.text = String::fromQString(lines[i]);
                run.text.replace(String(u"\u00A0"), String(u" "));
                paragraph.runs.push_back(run);
            }
        }
        if (paragraph.runs.empty()) {
            paragraph.runs.push_back(fromFormat(block.charFormat()));
        }
        text.paragraphs.push_back(paragraph);
    }
    return text;
}

void FreeBlocksTool::finishTextEditing()
{
    if (m_editedObject < 0) {
        return;
    }
    const int index = m_editedObject;
    PageText text;
    const bool hasText = !m_document.isNull();
    if (hasText) {
        text = textOfDocument();
        disconnect(m_document, nullptr, this, nullptr);
    }
    m_editedObject = -1;
    m_document = nullptr;
    m_nextFormatPos = -1;
    Score* s = score();
    if (s) {
        s->setEditedPageObject(-1);
    }
    emit textEditingChanged();
    m_callbacks.repaint();

    if (!hasText || !s || index >= int(s->pageObjects().size())) {
        return;
    }

    std::vector<PageObject> objects = s->pageObjects();
    PageObject& object = objects[index];
    text.verticalAlign = object.text.verticalAlign;
    if (object.type == PageObject::Type::Shape && object.text.paragraphs.empty()) {
        text.verticalAlign = 1;
    }
    if (text.empty()) {
        text.paragraphs.clear();
    }
    if (object.type == PageObject::Type::Text && text.empty()) {
        objects.erase(objects.begin() + index);
        m_selection.clear();
    } else {
        double height = object.rect.height();
        if (object.type == PageObject::Type::Text) { // it grows with the text
            height = std::max(height, rendering::score::layoutPageText(text, object.rect.width() * DPMM, 1).height / DPMM);
        }
        if (object.text == text && height == object.rect.height()) {
            return;
        }
        object.text = text;
        object.rect.setHeight(height);
    }
    setObjects(objects);

    // Drawing the box and writing in it is one thing
    INotationUndoStackPtr stack = m_callbacks.notation()->undoStack();
    if (stack->currentStateIndex() == m_undoBeforeText + 1 && m_undoBeforeText > 0 && m_newText) {
        stack->mergeCommands(m_undoBeforeText - 1);
    }
    m_newText = false;
    emit changed();
}

QVariantMap FreeBlocksTool::textGeometry() const
{
    const Score* s = score();
    if (!s || m_editedObject < 0 || m_editedObject >= int(s->pageObjects().size())) {
        return {};
    }
    const PageObject& object = s->pageObjects()[m_editedObject];
    const RectF box = rendering::score::textBox(object);
    const QPointF center = m_callbacks.toView(objectRect(object).center());
    return {
        { "x", center.x() },
        { "y", center.y() },
        { "width", box.width() * DPMM * m_viewScale },
        { "height", box.height() * DPMM * m_viewScale },
        { "scale", m_callbacks.scaling() / m_viewScale },
        { "rotation", object.rotation },
        { "verticalAlign", object.type == PageObject::Type::Shape && object.text.paragraphs.empty() ? 1 : object.text.verticalAlign }
    };
}

// ---------------------------------------------------------------------------------------------------------------------
// Pages

int FreeBlocksTool::pagesCount() const
{
    const Score* s = score();
    return s ? int(s->pages().size()) : 0;
}

void FreeBlocksTool::showPage(int index)
{
    m_page = std::clamp(index, 0, std::max(pagesCount() - 1, 0));
    select({});
    if (m_page < pagesCount()) {
        const Page* page = score()->pages()[m_page];
        m_callbacks.showRect(RectF(page->pos().x(), page->pos().y(), page->width(), page->height()));
    }
}

void FreeBlocksTool::goToPage(int index)
{
    finishTextEditing();
    showPage(index);
}

void FreeBlocksTool::addPage()
{
    finishTextEditing();
    if (const Page* page = currentPage()) {
        const int index = int(score()->pageIdx(page)) + 1;
        interaction()->addBlankPage(page);
        showPage(index);
    }
}

void FreeBlocksTool::removePage()
{
    finishTextEditing();
    const Page* page = currentPage();
    if (!page || pagesCount() < 2) {
        return;
    }
    const int index = int(score()->pageIdx(page));
    m_selection.clear();
    interaction()->removePage(page);
    showPage(std::min(index, pagesCount() - 1));
}

//! The blocks of staves with their music
void FreeBlocksTool::copyPageTo(const Page* from, int to)
{
    std::vector<const Measure*> blocks;
    for (const System* system : from->systems()) {
        if (isBlock(system)) {
            blocks.push_back(system->firstMeasure());
        }
    }
    for (const Measure* m : blocks) {
        const FreeBlockCopy copy = interaction()->copyFreeBlock(m->system());
        interaction()->pasteFreeBlock(score()->pages()[to], copy);
    }
}

void FreeBlocksTool::duplicatePage()
{
    finishTextEditing();
    const Page* page = currentPage();
    if (!page) {
        return;
    }
    const int index = int(score()->pageIdx(page));
    {
        OneUndoStep step(m_callbacks.notation());
        const int offset = nextGroup(); // the groups of the copy are others

        interaction()->addBlankPage(page);
        std::vector<PageObject> objects = score()->pageObjects();
        std::vector<PageObject> copies;
        for (PageObject object : objects) {
            if (object.page == index) {
                object.page = index + 1;
                object.group += object.group ? offset : 0;
                copies.push_back(object);
            }
        }
        if (!copies.empty()) {
            objects.insert(objects.end(), copies.begin(), copies.end());
            setObjects(objects);
        }

        copyPageTo(score()->pages()[index], index + 1);
        std::vector<const Measure*> grouped;
        for (const System* system : score()->pages()[index + 1]->systems()) {
            if (isBlock(system) && EditFreeBlocks::blockOf(system).group) {
                grouped.push_back(system->firstMeasure());
            }
        }
        for (const Measure* m : grouped) {
            interaction()->setFreeBlockGroup(m->system(), EditFreeBlocks::blockOf(m->system()).group + offset);
        }
    }
    showPage(index + 1);
}

//! The first of the two pages goes after the second
void FreeBlocksTool::movePage(int step)
{
    finishTextEditing();
    const Page* page = currentPage();
    if (!page || !step) {
        return;
    }
    const int index = int(score()->pageIdx(page));
    const int first = step < 0 ? index - 1 : index;
    if (first < 0 || first + 1 >= pagesCount()) {
        return;
    }
    for (const System* system : score()->pages()[first]->systems()) {
        if (!system->firstMeasure()) { // a frame, as the one of the title: it stays at the beginning
            return;
        }
    }
    {
        OneUndoStep undoStep(m_callbacks.notation());
        interaction()->addBlankPage(score()->pages()[first + 1]);
        copyPageTo(score()->pages()[first], first + 2);
        std::vector<PageObject> objects = score()->pageObjects();
        for (PageObject& object : objects) {
            if (object.page == first) {
                object.page = first + 2;
            }
        }
        setObjects(objects);
        m_selection.clear();
        interaction()->removePage(score()->pages()[first]);
    }
    showPage(index + (step < 0 ? -1 : 1));
}

static const std::vector<StyleId> HEADERS_AND_FOOTERS {
    StyleId::evenHeaderL, StyleId::evenHeaderC, StyleId::evenHeaderR, StyleId::oddHeaderL, StyleId::oddHeaderC, StyleId::oddHeaderR,
    StyleId::evenFooterL, StyleId::evenFooterC, StyleId::evenFooterR, StyleId::oddFooterL, StyleId::oddFooterC, StyleId::oddFooterR
};

static const std::vector<String> PAGE_NUMBER_MACROS { u"$p", u"$P", u"$N" };

//! The one in the headers and footers, that is always in the same place. See insertPageNumber
bool FreeBlocksTool::automaticPageNumber() const
{
    const Score* s = score();
    if (!s) {
        return false;
    }
    return std::any_of(HEADERS_AND_FOOTERS.begin(), HEADERS_AND_FOOTERS.end(), [s](StyleId id) {
        const bool isHeader = id < StyleId::showFooter;
        const String text = s->style().styleSt(id);
        return s->style().styleB(isHeader ? StyleId::showHeader : StyleId::showFooter)
               && std::any_of(PAGE_NUMBER_MACROS.begin(), PAGE_NUMBER_MACROS.end(), [&text](const String& m) { return text.contains(m); });
    });
}

void FreeBlocksTool::setAutomaticPageNumber(bool shown)
{
    INotationPtr notation = m_callbacks.notation();
    if (!notation || shown == automaticPageNumber()) {
        return;
    }
    INotationUndoStackPtr stack = notation->undoStack();
    stack->prepareChanges(muse::TranslatableString("undoableAction", "Page number"));
    if (shown) {
        notation->style()->setStyleValue(StyleId::showHeader, true);
        notation->style()->setStyleValue(StyleId::evenHeaderL, String(u"$p"));
        notation->style()->setStyleValue(StyleId::oddHeaderR, String(u"$p"));
    } else {
        for (StyleId id : HEADERS_AND_FOOTERS) {
            const String before = score()->style().styleSt(id);
            String text = before;
            for (const String& macro : PAGE_NUMBER_MACROS) {
                text.replace(macro, String());
            }
            if (text != before) {
                notation->style()->setStyleValue(id, text.trimmed());
            }
        }
    }
    stack->commitChanges();
    emit changed();
}

static int backgroundOf(const std::vector<PageObject>& objects, int page)
{
    int result = -1;
    for (int i = 0; i < int(objects.size()); ++i) {
        if (objects[i].type == PageObject::Type::Background
            && (objects[i].page == page || (objects[i].page == PageObject::EVERY_PAGE && result < 0))) {
            result = i;
        }
    }
    return result;
}

QVariantMap FreeBlocksTool::background() const
{
    PageObject object;
    if (const Score* s = score()) {
        const int index = backgroundOf(s->pageObjects(), pageIndex());
        if (index >= 0) {
            object = s->pageObjects()[index];
        }
    }
    return {
        { "filled", object.fill.alpha() > 0 },
        { "fill", object.fill.toQColor() },
        { "gradient", object.fillEnd.alpha() > 0 },
        { "fillEnd", object.fillEnd.toQColor() },
        { "gradientAngle", object.gradientAngle },
        { "image", !object.image.empty() },
        { "everyPage", object.page == PageObject::EVERY_PAGE }
    };
}

void FreeBlocksTool::setBackgroundProperties(const QVariantMap& values)
{
    const Score* s = score();
    if (!s) {
        return;
    }
    const int page = pageIndex();
    std::vector<PageObject> objects = s->pageObjects();
    int index = backgroundOf(objects, page);
    if (index < 0) {
        PageObject object;
        object.type = PageObject::Type::Background;
        object.page = page;
        objects.insert(objects.begin(), object);
        for (Item& item : m_selection) {
            item.id += item.isBlock ? 0 : 1;
        }
        index = 0;
    }

    PageObject& object = objects[index];
    for (auto it = values.begin(); it != values.end(); ++it) {
        if (it.key() == "image") {
            object.image = it.value().toString().isEmpty() ? ByteArray() : loadImage(it.value().toString());
        } else {
            apply(object, it.key(), it.value());
        }
    }

    const bool isEmpty = object.fill.alpha() == 0 && object.image.empty();
    const bool forAll = values.value("everyPage").toBool();
    std::vector<PageObject> result;
    std::vector<Item> selection;
    for (int i = 0; i < int(objects.size()); ++i) {
        const bool isOther = i != index && objects[i].type == PageObject::Type::Background;
        if ((i == index && isEmpty) || (isOther && forAll)) {
            continue;
        }
        if (isSelected({ false, i })) {
            selection.push_back({ false, int(result.size()) });
        }
        result.push_back(objects[i]);
    }
    for (const Item& item : m_selection) {
        if (item.isBlock) {
            selection.push_back(item);
        }
    }
    m_page = page;
    setObjects(result);
    select(selection);
}

void FreeBlocksTool::chooseBackgroundImage()
{
    selectImage([this](const QString& path) {
        setBackgroundProperties({ { "image", path } });
    });
}

// ---------------------------------------------------------------------------------------------------------------------
// Templates

QString FreeBlocksTool::templatesPath() const
{
    return m_callbacks.dataPath().toQString() + "/page_templates";
}

QStringList FreeBlocksTool::templates() const
{
    QStringList names;
    for (const QString& file : QDir(templatesPath()).entryList({ "*.json" }, QDir::Files, QDir::Name | QDir::IgnoreCase)) {
        names << QUrl::fromPercentEncoding(file.chopped(5).toUtf8());
    }
    return names;
}

static QString templateFileName(const QString& name)
{
    return QString::fromLatin1(QUrl::toPercentEncoding(name, " ")) + ".json";
}

void FreeBlocksTool::saveTemplate(const QString& name)
{
    finishTextEditing();
    const Page* page = currentPage();
    const QString title = name.trimmed().left(60);
    if (!page || title.isEmpty()) {
        return;
    }
    const int index = int(score()->pageIdx(page));

    QJsonArray blocks;
    for (const System* system : page->systems()) {
        if (!isBlock(system)) {
            continue;
        }
        const FreeBlock block = EditFreeBlocks::blockOf(system);
        const RectF rect = scaled(blockRect(system).translated(PointF() - page->pos()), 1.0 / DPMM);
        const StringList ids = block.parts.split(u',');
        QJsonArray parts;
        for (const Part* part : score()->parts()) {
            if (block.parts.isEmpty() || ids.contains(String::number(size_t(part->id().toUint64())))) {
                parts << part->partName().toQString();
            }
        }
        int measures = 0;
        for (const MeasureBase* mb : system->measures()) {
            measures += mb->isMeasure();
        }
        blocks << QJsonObject { { "x", rect.x() }, { "y", rect.y() }, { "width", rect.width() }, { "parts", parts },
            { "freeTime", block.freeTime }, { "group", block.group }, { "measures", measures } };
    }

    std::vector<PageObject> objects;
    for (const PageObject& object : score()->pageObjects()) {
        if (object.page == index) {
            objects.push_back(object);
            objects.back().page = 0;
        }
    }
    ByteArray data;
    io::Buffer buffer(&data);
    buffer.open(io::IODevice::WriteOnly);
    XmlWriter xml(&buffer);
    xml.startDocument();
    writePageObjects(objects, xml);
    xml.flush();

    QDir().mkpath(templatesPath());
    QFile file(templatesPath() + '/' + templateFileName(title));
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(QJsonObject { { "blocks", blocks }, { "objects", QString::fromUtf8(data.toQByteArray()) } }).toJson());
    }
    emit templatesChanged();
}

void FreeBlocksTool::removeTemplate(const QString& name)
{
    QFile::remove(templatesPath() + '/' + templateFileName(name));
    emit templatesChanged();
}

void FreeBlocksTool::addPageFromTemplate(const QString& name)
{
    finishTextEditing();
    QFile file(templatesPath() + '/' + templateFileName(name));
    const Page* page = currentPage();
    if (!page || !file.open(QIODevice::ReadOnly)) {
        return;
    }
    const QJsonObject json = QJsonDocument::fromJson(file.readAll()).object();
    const int index = int(score()->pageIdx(page)) + 1;
    {
        OneUndoStep step(m_callbacks.notation());
        const int offset = nextGroup();
        interaction()->addBlankPage(page);

        const ByteArray data = ByteArray::fromQByteArray(json["objects"].toString().toUtf8());
        XmlReader xml(data);
        std::vector<PageObject> objects = score()->pageObjects();
        bool hasObjects = false;
        while (xml.readNextStartElement()) {
            if (xml.name() != "PageObjects") {
                xml.unknown();
                continue;
            }
            for (PageObject& object : readPageObjects(xml)) {
                object.page = index;
                object.group += object.group ? offset : 0;
                objects.push_back(object);
                hasObjects = true;
            }
        }
        if (hasObjects) {
            setObjects(objects);
        }

        for (const QJsonValue& value : json["blocks"].toArray()) {
            const QJsonObject object = value.toObject();
            // The instruments with the same names, each one once
            QStringList names;
            for (const QJsonValue& part : object["parts"].toArray()) {
                names << part.toString();
            }
            QStringList ids;
            for (const Part* part : score()->parts()) {
                if (names.removeOne(part->partName().toQString())) {
                    ids << QString::number(part->id().toUint64());
                }
            }
            FreeBlock block;
            block.pos = PointF(object["x"].toDouble(), object["y"].toDouble());
            block.width = object["width"].toDouble(DEFAULT_WIDTH_MM);
            block.parts = ids.isEmpty() ? partsOfNewBlock() : String::fromQString(ids.join(','));
            block.freeTime = object["freeTime"].toBool();
            block.group = object["group"].toInt() ? object["group"].toInt() + offset : 0;
            interaction()->addFreeBlock(score()->pages()[index], block, std::clamp(object["measures"].toInt(1), 1, 100));
        }
    }
    showPage(index);
}

// ---------------------------------------------------------------------------------------------------------------------
// Grids

bool FreeBlocksTool::gridVisible() const { return m_gridVisible; }
bool FreeBlocksTool::gridSnap() const { return m_gridSnap; }
double FreeBlocksTool::gridSize() const { return m_gridSize; }
bool FreeBlocksTool::musicGridVisible() const { return m_musicGridVisible; }
bool FreeBlocksTool::musicGridSnap() const { return m_musicGridSnap; }

void FreeBlocksTool::setGridVisible(bool visible)
{
    m_gridVisible = visible;
    QSettings().setValue("arrange/gridVisible", visible);
    m_callbacks.repaint();
    emit gridChanged();
}

void FreeBlocksTool::setGridSnap(bool snap)
{
    m_gridSnap = snap;
    QSettings().setValue("arrange/gridSnap", snap);
    emit gridChanged();
}

void FreeBlocksTool::setGridSize(double size)
{
    m_gridSize = std::clamp(size, 0.5, 100.0);
    QSettings().setValue("arrange/gridSize", m_gridSize);
    m_callbacks.repaint();
    emit gridChanged();
}

void FreeBlocksTool::setMusicGridVisible(bool visible)
{
    m_musicGridVisible = visible;
    QSettings().setValue("arrange/musicGridVisible", visible);
    m_callbacks.repaint();
    emit gridChanged();
}

void FreeBlocksTool::setMusicGridSnap(bool snap)
{
    m_musicGridSnap = snap;
    QSettings().setValue("arrange/musicGridSnap", snap);
    emit gridChanged();
}

//! The barlines, the beats (also where there are no notes) and the lines of the staves
FreeBlocksTool::MusicGrid FreeBlocksTool::musicGridOf(const System* system) const
{
    MusicGrid grid;
    grid.rect = blockRect(system);
    const Score* s = score();
    const Fraction tick = system->firstMeasure()->tick();

    for (staff_idx_t i = 0; i < s->nstaves(); ++i) {
        const SysStaff* sysStaff = system->staff(i);
        const Staff* staff = s->staff(i);
        if (sysStaff && sysStaff->show() && staff) {
            grid.staves.emplace_back(system->canvasPos().y() + sysStaff->y(), staff->lineDistance(tick) * staff->spatium(tick));
            grid.lines.push_back(std::max(1, staff->lines(tick)));
        }
    }

    for (const MeasureBase* mb : system->measures()) {
        if (!mb->isMeasure()) {
            continue;
        }
        const Measure* m = toMeasure(mb);
        const double x = m->canvasPos().x();
        grid.barlines.push_back(x);
        grid.barlines.push_back(x + m->width());
        for (const Segment* s2 = m->first(SegmentType::BarLine); s2; s2 = s2->next(SegmentType::BarLine)) {
            if (s2->enabled()) { // of some instruments only: see Staff::meterBar
                grid.barlines.push_back(x + s2->x());
            }
        }

        std::map<int, double> known; // from the start of the measure
        for (const Segment* segment = m->first(SegmentType::ChordRest); segment; segment = segment->next(SegmentType::ChordRest)) {
            known[segment->rtick().ticks()] = x + segment->x();
            grid.beats.push_back(x + segment->x());
        }
        if (known.empty()) {
            known[0] = x;
        }
        known[m->ticks().ticks()] = x + m->width();

        const int beat = std::max(1, TimeSigFrac(m->timesig()).beatTicks());
        for (int t = 0; t < m->ticks().ticks(); t += beat) {
            const auto after = known.lower_bound(t);
            if (after == known.end() || after->first == t || after == known.begin()) {
                continue; // a note is there
            }
            const auto before = std::prev(after);
            grid.beats.push_back(before->second + (after->second - before->second) * (t - before->first)
                                 / double(after->first - before->first));
        }
    }
    return grid;
}

FreeBlocksTool::Edges FreeBlocksTool::edgesOn(const Page* page, const RectF& near, bool withSelection) const
{
    Edges edges;
    const PointF pos = page->pos();
    const int pageIndex = int(score()->pageIdx(page));

    edges.x = { pos.x() + page->lm(), pos.x() + page->width() - page->rm() };
    edges.y = { pos.y() + page->tm(), pos.y() + page->height() - page->bm() };
    edges.centerX = { pos.x() + page->width() * 0.5 };
    edges.centerY = { pos.y() + page->height() * 0.5 };

    auto add = [&edges](const RectF& r) {
        edges.x.push_back(r.left());
        edges.x.push_back(r.right());
        edges.y.push_back(r.top());
        edges.y.push_back(r.bottom());
        edges.centerX.push_back(r.center().x());
        edges.centerY.push_back(r.center().y());
    };

    const bool blockMoves = !withSelection && std::any_of(m_selection.begin(), m_selection.end(), [](const Item& i) { return i.isBlock; });
    const System* nearest = nullptr;
    double nearestDistance = MUSIC_GRID_REACH_MM * DPMM;
    for (const System* system : page->systems()) {
        if (!isBlock(system) || (!withSelection && isSelected(itemOf(system)))) {
            continue;
        }
        const RectF r = blockRect(system);
        add(r);
        const double d = std::max({ 0.0, r.top() - near.bottom(), near.top() - r.bottom() });
        if (d < nearestDistance && near.right() >= r.left() - SNAP_MM * DPMM && near.left() <= r.right() + SNAP_MM * DPMM) {
            nearest = system;
            nearestDistance = d;
        }
    }

    const std::vector<PageObject>& objects = score()->pageObjects();
    for (int i = 0; i < int(objects.size()); ++i) {
        const PageObject& object = objects[i];
        if ((object.page == pageIndex || object.page == PageObject::EVERY_PAGE) && object.type != PageObject::Type::Background
            && (withSelection || !isSelected({ false, i }))) {
            add(boundsOf(Item { false, i }));
        }
    }

    if (m_musicGridSnap && nearest) {
        const MusicGrid grid = musicGridOf(nearest);
        for (const std::vector<double>* xs : { &grid.barlines, &grid.beats }) {
            edges.x.insert(edges.x.end(), xs->begin(), xs->end());
            edges.centerX.insert(edges.centerX.end(), xs->begin(), xs->end());
        }
        // The lines and the spaces, also above and below the staff
        for (size_t i = 0; !blockMoves && i < grid.staves.size(); ++i) {
            const auto& [top, distance] = grid.staves[i];
            for (int k = -12; k <= 2 * (grid.lines[i] - 1) + 12; ++k) {
                edges.y.push_back(top + k * distance * 0.5);
                edges.centerY.push_back(top + k * distance * 0.5);
            }
        }
    }
    return edges;
}

//! How much to move something to align it. Not the whole rectangle: only its top left
PointF FreeBlocksTool::snapOffset(const RectF& rect, bool wholeRect, bool withSelection)
{
    m_guides.clear();
    const Page* page = pageAt(rect.center());
    if (!page) {
        page = pageAt(rect.topLeft());
    }
    if (!page) {
        return PointF();
    }

    const double reach = (m_gridSnap ? std::min(SNAP_MM, m_gridSize * 0.3) : SNAP_MM) * DPMM;
    const Edges edges = edgesOn(page, rect, withSelection);

    struct Best {
        double distance = 0.0;
        double offset = 0.0;
        double guide = 0.0;
        bool found = false;
    };
    auto look = [](Best& best, double edge, const std::vector<double>& targets) {
        for (double target : targets) {
            if (std::abs(target - edge) < best.distance - 0.001) {
                best = { std::abs(target - edge), target - edge, target, true };
            }
        }
    };
    Best x { reach };
    Best y { reach };
    look(x, rect.left(), edges.x);
    look(y, rect.top(), edges.y);
    if (wholeRect) {
        look(x, rect.right(), edges.x);
        look(y, rect.bottom(), edges.y);
        look(x, rect.center().x(), edges.centerX);
        look(y, rect.center().y(), edges.centerY);
    } else {
        look(x, rect.left(), edges.centerX);
        look(y, rect.top(), edges.centerY);
    }

    const PointF pos = page->pos();
    if (x.found) {
        m_guides.push_back(LineF(x.guide, pos.y(), x.guide, pos.y() + page->height()));
    } else if (m_gridSnap) {
        const double step = m_gridSize * DPMM;
        x.offset = pos.x() + std::round((rect.left() - pos.x()) / step) * step - rect.left();
    }
    if (y.found) {
        m_guides.push_back(LineF(pos.x(), y.guide, pos.x() + page->width(), y.guide));
    } else if (m_gridSnap) {
        const double step = m_gridSize * DPMM;
        y.offset = pos.y() + std::round((rect.top() - pos.y()) / step) * step - rect.top();
    }
    return PointF(x.offset, y.offset);
}

PointF FreeBlocksTool::snapped(const PointF& pos)
{
    return pos + snapOffset(RectF(pos.x(), pos.y(), 0.0, 0.0), false, m_action == Action::Create || m_action == Action::None);
}

// ---------------------------------------------------------------------------------------------------------------------
// The pointer

void FreeBlocksTool::pointerPress(const PointF& pos, Qt::KeyboardModifiers modifiers)
{
    const bool wasEditing = m_editedObject >= 0;
    finishTextEditing();

    m_action = Action::None;
    m_moved = false;
    m_guides.clear();
    m_pressPos = pos;

    if (!score()) {
        return;
    }
    const Page* page = pageAt(pos);
    if (page) {
        m_page = int(score()->pageIdx(page));
    }

    if (m_insertType == Select) {
        const std::vector<PointF> points = handles();
        for (size_t i = 0; i < points.size(); ++i) {
            if (distance(points[i], pos) <= handleRadius() * 1.8) {
                m_action = m_cropping ? Action::Crop : i == ROTATE_HANDLE ? Action::Rotate : Action::Resize;
                m_handle = i;
                const System* system = selectedSystem();
                m_startRect = m_rect = system ? blockRect(system) : objectRect(*selectedObject());
                m_angle = system ? 0.0 : selectedObject()->rotation;
                return;
            }
        }

        if (m_cropping) {
            const PageObject* object = selectedObject();
            const RectF rect = object ? objectRect(*object) : RectF();
            if (object && rect.contains(rotated(pos, rect.center(), -object->rotation))) {
                m_action = Action::MovePicture;
                m_startRect = m_rect = rect;
                m_crop = object->crop;
                return;
            }
            setCropping(false);
        }

        if (InstrumentName* name = objectAt(pos, false) < 0 ? nameAt(pos) : nullptr) {
            m_nameTick = name->system()->first()->tick().ticks();
            m_nameStaff = name->staffIdx();
            const std::vector<InstrumentName*>& names = name->sysStaff()->instrumentNames;
            m_nameIndex = std::find(names.begin(), names.end(), name) - names.begin();
            m_action = Action::MoveName;
            m_startRect = m_rect = name->canvasBoundingRect();
            select({});
            return;
        }

        m_addToSelection = modifiers & (Qt::ShiftModifier | Qt::ControlModifier);

        // What is selected can be moved also if there is something over it
        const std::vector<Item> items = itemsAt(pos);
        Item item = items.empty() ? Item() : items.front();
        m_wasSelected = false;
        if (!m_addToSelection) {
            const auto it = std::find_if(items.begin(), items.end(), [this](const Item& i) { return isSelected(i); });
            if (it != items.end()) {
                item = *it;
                m_wasSelected = withGroups({ item }).size() == m_selection.size();
            }
        }
        m_pressed = item;
        if (item.id >= 0) {
            const std::vector<Item> items = withGroups({ item });
            if (m_addToSelection) {
                std::vector<Item> selection = m_selection;
                const bool remove = isSelected(item);
                muse::remove_if(selection, [&items](const Item& i) { return std::find(items.begin(), items.end(), i) != items.end(); });
                if (!remove) {
                    selection.insert(selection.end(), items.begin(), items.end());
                }
                select(selection);
                if (remove) {
                    return;
                }
            } else if (!isSelected(item)) {
                select(items);
            }
            m_action = Action::Move;
            m_startRect = m_rect = boundsOf(m_selection);
            return;
        }

        if (!m_addToSelection) {
            select({});
        }
        if (!wasEditing) {
            m_action = Action::Marquee;
            m_rect = RectF(pos.x(), pos.y(), 0.0, 0.0);
        }
        return;
    }

    if (page) {
        if (m_insertType != Freehand && !(modifiers & Qt::AltModifier)) {
            m_pressPos = snapped(pos);
        }
        m_action = Action::Create;
        m_rect = RectF(m_pressPos.x(), m_pressPos.y(), 0.0, 0.0);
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

    const bool shift = modifiers & Qt::ShiftModifier;
    const bool snaps = !(modifiers & Qt::AltModifier);

    switch (m_action) {
    case Action::Move:
        if (shift && !m_addToSelection) {
            straighten(delta);
        }
        m_rect = m_startRect.translated(delta);
        if (snaps) {
            m_rect.translate(snapOffset(m_rect, true, false));
        }
        break;
    case Action::MoveName:
        if (shift) {
            straighten(delta);
        }
        m_rect = m_startRect.translated(delta);
        break;
    case Action::Resize:
        resizeTo(pos, modifiers);
        break;
    case Action::Rotate: {
        const PointF d = pos - m_startRect.center();
        double angle = std::atan2(d.y(), d.x()) * 180.0 / M_PI + 90.0;
        const double step = shift ? 15.0 : 45.0;
        const double nearest = std::round(angle / step) * step;
        if (shift || (snaps && std::abs(angle - nearest) < 3.0)) {
            angle = nearest;
        }
        m_angle = std::fmod(angle + 360.0, 360.0);
        break;
    }
    case Action::Create: {
        delta = (snaps ? snapped(pos) : pos) - m_pressPos;
        if (m_insertType == Line) {
            if (shift) {
                straighten(delta);
                m_guides.clear();
            }
            m_rect = RectF(m_pressPos.x(), m_pressPos.y(), delta.x(), delta.y());
            break;
        }
        if (shift && m_insertType == Shape) {
            const double size = std::max(std::abs(delta.x()), std::abs(delta.y()));
            delta = PointF(std::copysign(size, delta.x()), std::copysign(size, delta.y()));
            m_guides.clear();
        }
        m_rect = RectF(m_pressPos.x(), m_pressPos.y(), delta.x(), delta.y()).normalized();
        break;
    }
    case Action::Crop:
        cropTo(pos);
        break;
    case Action::MovePicture:
        movePictureTo(pos);
        break;
    case Action::Marquee:
        m_rect = RectF(m_pressPos.x(), m_pressPos.y(), delta.x(), delta.y()).normalized();
        break;
    case Action::None:
        break;
    }

    m_callbacks.repaint();
}

void FreeBlocksTool::resizeTo(const PointF& pointer, Qt::KeyboardModifiers modifiers)
{
    const bool shift = modifiers & Qt::ShiftModifier;
    const PageObject* object = selectedObject();
    const PointF pos = modifiers & Qt::AltModifier || (object && object->rotation != 0.0) ? pointer : snapped(pointer);

    if (!object) {
        const double minWidth = EditFreeBlocks::MIN_WIDTH * DPMM;
        const double width = std::max(m_handle == 0 ? m_startRect.right() - pos.x() : pos.x() - m_startRect.left(), minWidth);
        m_rect = RectF(m_handle == 0 ? m_startRect.right() - width : m_startRect.x(), m_startRect.y(), width, m_startRect.height());
        return;
    }

    if (object->isLine()) {
        const PointF fixed = m_handle == 0 ? endOf(m_startRect) : m_startRect.topLeft();
        PointF d = pos - fixed;
        if (shift) {
            straighten(d);
        }
        m_rect = m_handle == 0 ? RectF(fixed.x() + d.x(), fixed.y() + d.y(), -d.x(), -d.y()) : RectF(fixed.x(), fixed.y(), d.x(), d.y());
        return;
    }

    // Without the rotation, from the center. The opposite side does not move
    static constexpr int SIDE_X[] { -1, 0, 1, 1, 1, 0, -1, -1 };
    static constexpr int SIDE_Y[] { -1, -1, -1, 0, 1, 1, 1, 0 };
    const int sideX = SIDE_X[m_handle];
    const int sideY = SIDE_Y[m_handle];
    const PointF center = m_startRect.center();
    const PointF d = rotated(pos, center, -object->rotation) - center;
    const double oldWidth = m_startRect.width();
    const double oldHeight = m_startRect.height();
    const double minSize = DPMM;
    double width = sideX ? std::max(sideX * d.x() + oldWidth / 2, minSize) : oldWidth;
    double height = sideY ? std::max(sideY * d.y() + oldHeight / 2, minSize) : oldHeight;
    if (sideX && sideY && shift != (object->type == PageObject::Type::Image) && oldWidth > 0.0 && oldHeight > 0.0) {
        const double k = std::max(width / oldWidth, height / oldHeight);
        width = oldWidth * k;
        height = oldHeight * k;
    }
    const PointF newCenter = rotated(center + PointF(sideX * (width - oldWidth) / 2, sideY * (height - oldHeight) / 2), center,
                                     object->rotation);
    m_rect = RectF(newCenter.x() - width / 2, newCenter.y() - height / 2, width, height);
}

//! With what the pointer is doing
PageObject FreeBlocksTool::beingChanged(const PageObject& object) const
{
    PageObject result = object;
    switch (m_action) {
    case Action::Move:
        result.rect.translate((m_rect.x() - m_startRect.x()) / DPMM, (m_rect.y() - m_startRect.y()) / DPMM);
        break;
    case Action::Resize:
        result.rect = scaled(m_rect.translated(PointF() - pagePos(object)), 1.0 / DPMM);
        break;
    case Action::Rotate:
        result.rotation = m_angle;
        break;
    case Action::Crop:
        result.rect = scaled(m_rect.translated(PointF() - pagePos(object)), 1.0 / DPMM);
        result.crop = m_crop;
        break;
    case Action::MovePicture:
        result.crop = m_crop;
        break;
    default:
        break;
    }
    return result;
}

void FreeBlocksTool::moveItems(const std::vector<std::pair<Item, PointF> >& moves)
{
    OneUndoStep step(m_callbacks.notation());
    const double keep = 10.0 * DPMM; // of each thing on the page, or it could not be taken back

    // On the page where its middle is
    auto placeOf = [&](const RectF& bounds, const Page* from, bool isBlock) {
        const Page* page = pageAt(bounds.center());
        page = page ? page : from;
        const PointF pos = bounds.topLeft() - page->pos();
        return std::make_pair(page, PointF(std::clamp(pos.x(), std::min(0.0, keep - bounds.width()), page->width() - keep),
                                           std::clamp(pos.y(), isBlock ? 0.0 : std::min(0.0, keep - bounds.height()),
                                                      page->height() - keep)));
    };

    std::vector<PageObject> objects = score()->pageObjects();
    bool objectsChange = false;
    struct BlockMove {
        const Measure* measure = nullptr;
        PointF offset;
    };
    std::vector<BlockMove> blocks;
    std::vector<Item> selection;
    const std::vector<Page*>& pages = score()->pages();

    for (const auto& [item, offset] : moves) {
        if (const System* system = systemOf(item)) {
            blocks.push_back({ system->firstMeasure(), offset });
        } else if (objectOf(item)) {
            selection.push_back(item);
            PageObject& object = objects[item.id];
            const RectF bounds = boundsOf(item).translated(offset);
            const bool everyPage = object.page == PageObject::EVERY_PAGE;
            const int index = everyPage ? pageIndex() : object.page;
            const auto [page, pos] = placeOf(bounds, pages[std::clamp(index, 0, int(pages.size()) - 1)], false);
            const PointF total = offset + (page->pos() + pos - bounds.topLeft());
            object.rect = scaled(objectRect(object).translated(total + PointF() - page->pos()), 1.0 / DPMM);
            if (!everyPage) {
                object.page = int(score()->pageIdx(page));
            }
            objectsChange = objectsChange || std::hypot(total.x(), total.y()) > 0.001;
        }
    }
    if (objectsChange) {
        setObjects(objects);
    }

    for (BlockMove& block : blocks) {
        const System* system = block.measure->system();
        const RectF bounds = blockRect(system).translated(block.offset);
        const auto [page, pos] = placeOf(bounds, system->page(), true);
        if (page == system->page()) {
            interaction()->placeFreeBlock(system, pos / DPMM, bounds.width() / DPMM);
        } else {
            const Fraction tick = interaction()->moveFreeBlockToPage(system, page, pos / DPMM);
            block.measure = tick < Fraction(0, 1) ? nullptr : score()->tick2measure(tick);
        }
    }
    for (const BlockMove& block : blocks) {
        if (block.measure) {
            selection.push_back({ true, block.measure->tick().ticks() });
        }
    }
    select(selection);
}

PageObject FreeBlocksTool::newObject() const
{
    PageObject object = m_style;
    object.page = m_page;
    RectF rect = m_rect;

    switch (m_insertType) {
    case Text:
        object = PageObject();
        object.page = m_page;
        object.type = PageObject::Type::Text;
        if (rect.width() < 5.0 * DPMM) {
            rect.setWidth(70.0 * DPMM);
        }
        rect.setHeight(std::max(rect.height(), m_runStyle.size * 1.5 * DPI / PPI));
        break;
    case Shape:
        object.type = PageObject::Type::Shape;
        object.shape = String::fromQString(m_insertShape);
        if (!m_moved) {
            rect = RectF(rect.x(), rect.y(), 40.0 * DPMM, 25.0 * DPMM);
        }
        break;
    case Line:
        object.type = PageObject::Type::Line;
        object.shape = String::fromQString(m_insertShape.split(':').value(1));
        if (!m_moved) {
            rect = RectF(rect.x(), rect.y(), 40.0 * DPMM, object.shape.empty() ? 0.0 : 20.0 * DPMM);
        }
        break;
    case Freehand: {
        object.type = PageObject::Type::Pen;
        object.fill = object.fillEnd = Color(0, 0, 0, 0);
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
    case Select:
    case NewStaff:
    case FreeStaff:
        break;
    }

    if ((object.isLine() || object.type == PageObject::Type::Pen) && object.color.alpha() == 0) {
        object.color = Color(0, 0, 0); // or it would not be seen
    } else if (object.type == PageObject::Type::Shape && object.color.alpha() == 0 && object.fill.alpha() == 0) {
        object.color = Color(0, 0, 0);
    }
    object.rect = scaled(rect.translated(PointF() - pagePos(object)), 1.0 / DPMM);
    return object;
}

//! What was drawn (or only a click: the default size)
void FreeBlocksTool::create()
{
    const Page* page = pageAt(m_pressPos);
    if (!page || (m_insertType == Freehand && !m_moved)) {
        return;
    }
    m_page = int(score()->pageIdx(page));

    if (m_insertType == NewStaff || m_insertType == FreeStaff) {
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
        m_insertType = Select;
        selectBlock(interaction()->addFreeBlock(page, block, measures));
        return;
    }

    const PageObject object = newObject();
    if (m_insertType == Freehand) { // more strokes can follow
        std::vector<PageObject> objects = score()->pageObjects();
        objects.push_back(object);
        setObjects(objects);
        emit changed();
        return;
    }

    addObject(object);
    if (object.type == PageObject::Type::Text) {
        m_newText = true;
        startTextEditing();
    }
}

void FreeBlocksTool::pointerRelease(const PointF&)
{
    const Action action = m_action;
    const Score* s = score();

    if (s && action == Action::Create) {
        m_action = Action::None;
        create();
    } else if (s && action == Action::Marquee) {
        if (m_moved) {
            std::vector<Item> items = m_selection;
            auto add = [&](const Item& item) {
                if (m_rect.intersects(boundsOf(item)) || m_rect.contains(boundsOf(item).center())) {
                    items.push_back(item);
                }
            };
            for (const System* system : s->systems()) {
                if (isBlock(system)) {
                    add(itemOf(system));
                }
            }
            for (int i = 0; i < int(s->pageObjects().size()); ++i) {
                const PageObject& object = s->pageObjects()[i];
                // What is on every page is taken with a click
                if (object.type != PageObject::Type::Background && object.page != PageObject::EVERY_PAGE) {
                    add({ false, i });
                }
            }
            std::vector<Item> unique;
            for (const Item& item : withGroups(items)) {
                if (std::find(unique.begin(), unique.end(), item) == unique.end()) {
                    unique.push_back(item);
                }
            }
            select(unique);
        }
    } else if (s && m_moved && action != Action::None) {
        if (action == Action::Move) {
            const PointF offset = m_rect.topLeft() - m_startRect.topLeft();
            std::vector<std::pair<Item, PointF> > moves;
            for (const Item& item : m_selection) {
                moves.emplace_back(item, offset);
            }
            m_action = Action::None;
            moveItems(moves);
        } else if (action == Action::MoveName) {
            if (InstrumentName* name = movedName()) {
                interaction()->moveInstrumentName(name, name->offset() + m_rect.topLeft() - m_startRect.topLeft());
            }
        } else if (const System* system = selectedSystem()) {
            const PointF pos = (m_rect.topLeft() - system->page()->pos()) / DPMM;
            interaction()->placeFreeBlock(system, pos, m_rect.width() / DPMM);
        } else if (selectedObject()) {
            std::vector<PageObject> objects = s->pageObjects();
            PageObject& object = objects[m_selection.front().id];
            object = beingChanged(object);
            m_action = Action::None;
            setObjects(objects);
        }
    } else if (s && action == Action::Move && !m_addToSelection) { // only a click: this one, of the selected things
        const std::vector<Item> items = withGroups({ m_pressed });
        if (items.size() != m_selection.size()) {
            select(items);
        } else if (m_wasSelected) {
            selectBelow();
        }
    }

    m_action = Action::None;
    m_guides.clear();
    m_moved = false;
    m_penPoints.clear();
    m_callbacks.repaint();
    emit changed();
}

//! Like in a slide: into the object, here to write its text or its music
void FreeBlocksTool::doubleClick(const PointF& pos)
{
    if (m_insertType != Select || !score() || m_editedObject >= 0) {
        return;
    }
    m_action = Action::None;
    int index = objectAt(pos, false);
    if (index < 0) {
        const System* system = systemAt(pos);
        index = objectAt(pos, true);
        if (system && (index < 0 || isOnStaffLines(system, pos))) {
            setActive(false);
            m_inStaff = true;
            return;
        }
    }
    if (index < 0) {
        index = objectAt(pos, false, true);
    }
    if (index < 0) {
        index = objectAt(pos, true, true);
    }
    if (index >= 0) {
        selectObject(index);
        startTextEditing();
    }
}

//! The names of the instruments are moved alone, each one in its staff
InstrumentName* FreeBlocksTool::nameAt(const PointF& pos) const
{
    const Score* s = score();
    const double reach = handleRadius() * 0.5;
    for (const System* system : s->systems()) {
        if (!isBlock(system)) {
            continue;
        }
        for (const SysStaff* staff : system->staves()) {
            for (InstrumentName* name : staff->instrumentNames) {
                if (staff->show() && name->canvasBoundingRect().padded(reach).contains(pos)) {
                    return name;
                }
            }
        }
    }
    return nullptr;
}

InstrumentName* FreeBlocksTool::movedName() const
{
    for (const System* system : score()->systems()) {
        if (isBlock(system) && system->first()->tick().ticks() == m_nameTick && m_nameStaff < system->staves().size()) {
            return muse::value(system->staff(m_nameStaff)->instrumentNames, m_nameIndex);
        }
    }
    return nullptr;
}

bool FreeBlocksTool::canSelectBelow() const
{
    return m_active && m_selection.size() == 1 && itemsAt(m_pressPos).size() > 1;
}

void FreeBlocksTool::selectBelow()
{
    const std::vector<Item> items = itemsAt(m_pressPos);
    const auto it = std::find_if(items.begin(), items.end(), [this](const Item& item) { return isSelected(item); });
    if (items.size() > 1 && it != items.end()) {
        select(withGroups({ std::next(it) == items.end() ? items.front() : *std::next(it) }));
    }
}

void FreeBlocksTool::openContextMenu(const std::optional<PointF>& pos)
{
    if (!score() || m_action != Action::None) {
        return;
    }
    finishTextEditing();
    setCropping(false);
    if (m_insertType != Select) {
        m_insertType = Select;
    }

    PointF at;
    if (pos) {
        at = m_pressPos = *pos;
        if (const Page* page = pageAt(at)) {
            m_page = int(score()->pageIdx(page));
        }
        const std::vector<Item> items = itemsAt(at);
        if (items.empty()) {
            select({});
        } else if (std::none_of(items.begin(), items.end(), [this](const Item& item) { return isSelected(item); })) {
            select(withGroups({ items.front() }));
        }
    } else if (!m_selection.empty()) {
        at = m_pressPos = boundsOf(m_selection).center();
    } else if (const Page* page = currentPage()) {
        at = page->pos() + PointF(page->width() / 2, page->height() / 4);
    }
    emit changed();
    emit contextMenuRequested(m_callbacks.toView(at));
}

bool FreeBlocksTool::isPointerDown() const
{
    return m_action != Action::None;
}

bool FreeBlocksTool::isInStaff() const
{
    return m_inStaff && !m_active;
}

bool FreeBlocksTool::isLeavingStaff(const PointF& pos) const
{
    const Score* s = score();
    if (!isInStaff() || !s || m_callbacks.notation()->viewMode() != ViewMode::PAGE) {
        return false;
    }
    const double margin = LEAVE_STAFF_MM * DPMM;
    return std::none_of(s->systems().begin(), s->systems().end(), [&](const System* system) {
        return isBlock(system) && blockRect(system).adjusted(-margin, -margin, margin, margin).contains(pos);
    });
}

// ---------------------------------------------------------------------------------------------------------------------
// Keys

//! Letters and digits would write notes, that are not where the user is looking
static bool isNoteInputKey(int key, Qt::KeyboardModifiers modifiers)
{
    const bool isPlain = !(modifiers & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier));
    return isPlain && ((key >= Qt::Key_A && key <= Qt::Key_Z) || (key >= Qt::Key_0 && key <= Qt::Key_9));
}

bool FreeBlocksTool::acceptsKey(int key, Qt::KeyboardModifiers modifiers) const
{
    const bool hasSelection = !m_selection.empty();
    const bool ctrl = modifiers & Qt::ControlModifier;
    switch (key) {
    case Qt::Key_Escape:
        return true;
    case Qt::Key_A:
    case Qt::Key_V:
        return ctrl || isNoteInputKey(key, modifiers);
    case Qt::Key_C:
    case Qt::Key_X:
    case Qt::Key_D:
    case Qt::Key_G:
        return (hasSelection && ctrl) || isNoteInputKey(key, modifiers);
    case Qt::Key_Delete:
    case Qt::Key_Backspace:
    case Qt::Key_Left:
    case Qt::Key_Right:
    case Qt::Key_Up:
    case Qt::Key_Down:
        return hasSelection;
    case Qt::Key_F2:
    case Qt::Key_Return:
    case Qt::Key_Enter:
        return m_cropping || (selectedObject() && selectedObject()->canHaveText());
    default:
        return isNoteInputKey(key, modifiers);
    }
}

bool FreeBlocksTool::keyPress(int key, Qt::KeyboardModifiers modifiers)
{
    if (!acceptsKey(key, modifiers)) {
        return false;
    }

    if (key == Qt::Key_Escape) {
        if (m_editedObject >= 0) {
            finishTextEditing();
        } else if (m_action != Action::None) {
            m_action = Action::None;
            m_guides.clear();
            m_callbacks.repaint();
        } else if (m_cropping) {
            setCropping(false);
        } else if (m_insertType != Select) {
            setInsertType(Select);
        } else if (!m_selection.empty()) {
            select({});
        } else {
            setActive(false);
        }
        return true;
    }

    if (m_action != Action::None || isNoteInputKey(key, modifiers)) {
        return true; // nothing to do, but the others do not have to do something
    }

    double step = (m_gridSnap ? m_gridSize : 1.0) * DPMM;
    if (modifiers & Qt::ShiftModifier) {
        step = 10.0 * DPMM;
    } else if (modifiers & Qt::ControlModifier) {
        step = 0.2 * DPMM;
    }
    PointF offset;

    switch (key) {
    case Qt::Key_A:
        selectAll();
        return true;
    case Qt::Key_C:
        copy();
        return true;
    case Qt::Key_X:
        cut();
        return true;
    case Qt::Key_V:
        paste();
        return true;
    case Qt::Key_D:
        duplicateSelection();
        return true;
    case Qt::Key_G:
        if (modifiers & Qt::ShiftModifier) {
            ungroup();
        } else {
            group();
        }
        return true;
    case Qt::Key_Delete:
    case Qt::Key_Backspace:
        removeSelection();
        return true;
    case Qt::Key_F2:
    case Qt::Key_Return:
    case Qt::Key_Enter:
        if (m_cropping) {
            setCropping(false);
        } else {
            startTextEditing();
        }
        return true;
    case Qt::Key_Left:
        offset = PointF(-step, 0.0);
        break;
    case Qt::Key_Right:
        offset = PointF(step, 0.0);
        break;
    case Qt::Key_Up:
        offset = PointF(0.0, -step);
        break;
    default:
        offset = PointF(0.0, step);
        break;
    }

    std::vector<std::pair<Item, PointF> > moves;
    for (const Item& item : m_selection) {
        moves.emplace_back(item, offset);
    }
    moveItems(moves);
    return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Painting

void FreeBlocksTool::paintGrids(Painter* painter) const
{
    const double px = 1.0 / std::max(m_callbacks.scaling(), 0.01);
    const Score* s = score();

    if (m_gridVisible) {
        // Lines too close on the screen: every second one, and so on
        double step = m_gridSize * DPMM;
        while (step < 6.0 * px) {
            step *= 2.0;
        }
        std::vector<LineF> lines;
        for (const Page* page : s->pages()) {
            const PointF pos = page->pos();
            for (double x = step; x < page->width(); x += step) {
                lines.emplace_back(pos.x() + x, pos.y(), pos.x() + x, pos.y() + page->height());
            }
            for (double y = step; y < page->height(); y += step) {
                lines.emplace_back(pos.x(), pos.y() + y, pos.x() + page->width(), pos.y() + y);
            }
        }
        painter->setPen(Pen(Color(60, 130, 230, 70), px));
        painter->drawLines(lines);
    }

    if (m_musicGridVisible) {
        std::vector<LineF> barlines;
        std::vector<LineF> beats;
        std::vector<LineF> staffLines;
        const double out = 8.0 * DPMM;
        for (const System* system : s->systems()) {
            if (!isBlock(system)) {
                continue;
            }
            const MusicGrid grid = musicGridOf(system);
            const RectF& r = grid.rect;
            for (double x : grid.barlines) {
                barlines.emplace_back(x, r.top() - out, x, r.bottom() + out);
            }
            for (double x : grid.beats) {
                beats.emplace_back(x, r.top() - out, x, r.bottom() + out);
            }
            for (size_t i = 0; i < grid.staves.size(); ++i) {
                const auto& [top, distance] = grid.staves[i];
                for (int k = -4; k < grid.lines[i] + 4; ++k) {
                    staffLines.emplace_back(r.left(), top + k * distance, r.right(), top + k * distance);
                }
            }
        }
        painter->setPen(Pen(Color(230, 120, 30, 60), px));
        painter->drawLines(staffLines);
        painter->setPen(Pen(Color(230, 120, 30, 110), px, PenStyle::DashLine));
        painter->drawLines(beats);
        painter->setPen(Pen(Color(230, 120, 30, 200), 1.5 * px));
        painter->drawLines(barlines);
    }
}

//! The whole picture, darker where it is not seen
void FreeBlocksTool::paintCropping(Painter* painter, const PageObject& object) const
{
    PageObject seen = beingChanged(object);
    seen.opacity = 1.0;
    seen.shadow = false;
    PageObject whole = wholePicture(seen);
    whole.color = Color(0, 0, 0, 0);

    painter->save();
    painter->translate(pagePos(object));
    rendering::score::paintPageObject(painter, whole, {});
    painter->translate(seen.rect.center() * DPMM);
    painter->rotate(seen.rotation);

    const RectF in(-seen.rect.width() * DPMM / 2, -seen.rect.height() * DPMM / 2, seen.rect.width() * DPMM, seen.rect.height() * DPMM);
    const double w = in.width() / seen.crop.width();
    const double h = in.height() / seen.crop.height();
    const RectF out(in.left() - seen.crop.x() * w, in.top() - seen.crop.y() * h, w, h);
    const Brush veil(Color(0, 0, 0, 150));
    painter->fillRect(RectF(out.left(), out.top(), w, in.top() - out.top()), veil);
    painter->fillRect(RectF(out.left(), in.bottom(), w, out.bottom() - in.bottom()), veil);
    painter->fillRect(RectF(out.left(), in.top(), in.left() - out.left(), in.height()), veil);
    painter->fillRect(RectF(in.right(), in.top(), out.right() - in.right(), in.height()), veil);
    painter->setBrush(BrushStyle::NoBrush);
    painter->setPen(Pen(FRAME_COLOR, 1.5 / std::max(m_callbacks.scaling(), 0.01)));
    painter->drawRect(in);
    painter->restore();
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
    auto paintObject = [&](const PageObject& object) {
        rendering::score::PageObjectPaintOptions options;
        options.pageNumber = std::max(m_page, 0) + 1 + s->pageNumberOffset();
        painter->save();
        painter->translate(pagePos(object));
        rendering::score::paintPageObject(painter, object, options);
        painter->restore();
    };

    painter->save();
    painter->setAntialiasing(true);
    painter->setBrush(BrushStyle::NoBrush);
    paintGrids(painter);

    Color faint = FRAME_COLOR;
    faint.setAlpha(110);
    painter->setBrush(BrushStyle::NoBrush);
    for (const System* system : s->systems()) {
        if (isBlock(system)) {
            painter->setPen(isSelected(itemOf(system)) ? Pen(FRAME_COLOR, 2.0 * px) : Pen(faint, px, PenStyle::DashLine));
            painter->drawRect(frame(blockRect(system)));
        }
    }

    const std::vector<PageObject>& objects = s->pageObjects();
    for (int i = 0; i < int(objects.size()); ++i) {
        const PageObject& object = objects[i];
        const bool selected = isSelected({ false, i });
        // The lines and shapes are seen anyway
        if (object.type == PageObject::Type::Background || !(selected || object.type == PageObject::Type::Text)
            || (object.isLine() && m_selection.size() == 1)) {
            continue;
        }
        const RectF r = objectRect(object).normalized();
        painter->save();
        painter->translate(r.center());
        painter->rotate(object.rotation);
        painter->setPen(selected ? Pen(FRAME_COLOR, 1.5 * px) : Pen(faint, px, PenStyle::DashLine));
        painter->drawRect(RectF(-r.width() / 2, -r.height() / 2, r.width(), r.height()));
        painter->restore();
    }

    if (const PageObject* object = m_cropping ? selectedObject() : nullptr) {
        paintCropping(painter, *object);
    }

    if (m_action == Action::None) {
        const std::vector<PointF> points = handles();
        if (points.size() > ROTATE_HANDLE) {
            painter->setPen(Pen(FRAME_COLOR, px));
            painter->drawLine(points[1], points[ROTATE_HANDLE]);
        }
        painter->setPen(Pen(Color::WHITE, 1.5 * px));
        for (size_t i = 0; i < points.size(); ++i) {
            painter->setBrush(Brush(i == ROTATE_HANDLE ? GUIDE_COLOR : FRAME_COLOR));
            painter->drawEllipse(points[i], handleRadius(), handleRadius());
        }
        painter->setBrush(BrushStyle::NoBrush);
    }

    Color fill = GUIDE_COLOR;
    fill.setAlpha(40);
    if (m_action == Action::Create && (m_insertType == Freehand || (m_moved && m_insertType > Text))) {
        paintObject(newObject());
    } else if (m_moved && (m_action == Action::Marquee || m_action == Action::Create)) {
        painter->setPen(Pen(GUIDE_COLOR, 1.5 * px));
        painter->setBrush(Brush(fill));
        painter->drawRect(m_rect);
    } else if (m_moved && m_action != Action::None && !m_cropping) {
        const PointF offset = m_rect.topLeft() - m_startRect.topLeft();
        for (const Item& item : m_selection) {
            if (const PageObject* object = objectOf(item)) {
                PageObject changed = beingChanged(*object);
                changed.opacity *= 0.7;
                paintObject(changed);
            } else if (const System* system = systemOf(item)) {
                painter->setPen(Pen(GUIDE_COLOR, 1.5 * px));
                painter->setBrush(Brush(fill));
                painter->drawRect(frame(m_action == Action::Resize ? m_rect : blockRect(system).translated(offset)));
            }
        }
    }
    if (m_moved && m_action == Action::MoveName) {
        painter->setPen(Pen(GUIDE_COLOR, 1.5 * px));
        painter->setBrush(Brush(fill));
        painter->drawRect(m_rect);
    }
    painter->setBrush(BrushStyle::NoBrush);
    if (m_moved && !m_guides.empty()) {
        painter->setPen(Pen(GUIDE_COLOR, px, PenStyle::DashLine));
        painter->drawLines(m_guides);
    }

    painter->restore();
}
