/*
 * SPDX-License-Identifier: GPL-3.0-only
 * VibeScore - MuseScore Studio for mobile devices
 *
 * Copyright (C) 2026 VibeScore contributors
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
#include "analysisservice.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include <QtMath>

#include <QCryptographicHash>
#include <QDir>
#include <QPageLayout>
#include <QBuffer>
#include <QFile>
#include <QFileInfo>
#include <QLineF>
#include <QPageSize>
#include <QPdfWriter>
#include <QDateTime>
#include <QSettings>
#include <QUuid>

#ifdef Q_OS_ANDROID
#include <QJniEnvironment>
#include <QJniObject>
#include <QtCore/qnativeinterface.h>
#endif

#include "draw/painter.h"
#include "draw/types/pen.h"
#include "draw/types/brush.h"
#include "draw/types/font.h"
#include "draw/types/painterpath.h"

#include "engraving/dom/score.h"
#include "engraving/dom/measure.h"
#include "engraving/dom/system.h"
#include "engraving/dom/page.h"
#include "engraving/dom/segment.h"
#include "engraving/dom/chord.h"
#include "engraving/dom/note.h"
#include "engraving/dom/staff.h"
#include "engraving/dom/mscore.h"
#include "engraving/types/fraction.h"

#include "notation/inotation.h"
#include "notation/inotationelements.h"
#include "notation/inotationpainting.h"
#include "project/inotationproject.h"

#include "translation.h"
#include "log.h"

using namespace mu::analysis;
using namespace muse;

static constexpr double TEXT_CHAR_WIDTH = 0.6;   // of the text's height: an estimate of a character's width
static constexpr double TEXT_LINE_HEIGHT = 1.25;  // of the text's height
static constexpr double HANDLE_SP = 0.7;          // the size of the resize handles
static constexpr double ROTATE_HANDLE_SP = 2.5;   // the rotation handle: above the top edge
static constexpr int SAVE_DELAY_MS = 800;
static constexpr int SYNC_AFTER_SAVE_MS = 2500;
static constexpr int RELOAD_DELAY_MS = 500;
static constexpr double PEN_MIN_STEP_SP = 0.08;   // freehand: points closer than this are skipped
static constexpr double MIN_SHAPE_SP = 0.3;       // smaller lines/circles are taps, not shapes
static constexpr double HIT_TOLERANCE_SP = 0.6;
static constexpr double SYMBOL_SIZE_SP = 2.5;
static constexpr double TEXT_SIZE_SP = 1.8;

static const QString AUTHOR_ID_KEY = QStringLiteral("analysis/authorId");
static const QString AUTHOR_NAME_KEY = QStringLiteral("analysis/authorName");
static const QString HIDDEN_LAYERS_KEY = QStringLiteral("analysis/hiddenLayers");

static QPointF toQ(const PointF& p)
{
    return QPointF(p.x(), p.y());
}

//! The arc of a Curve: from a to b, bulging to the left of the a->b direction (above, when drawn left to right)
static void curveControls(const QPointF& a, const QPointF& b, QPointF& c1, QPointF& c2)
{
    const QPointF d = b - a;
    const QPointF normal(d.y(), -d.x()); // left of a->b, in screen coordinates (y down)
    const QPointF bulge = normal * 0.35;
    c1 = a + d * 0.25 + bulge;
    c2 = a + d * 0.75 + bulge;
}

//! A Bracket: along a->b, with hooks of `hook` towards the right of a->b (down, when drawn left to right)
static std::vector<QPointF> bracketPoints(const QPointF& a, const QPointF& b, double hook)
{
    const QLineF line(a, b);
    const double length = line.length();
    if (length <= 0) {
        return { a, b };
    }
    const QPointF unit = (b - a) / length;
    const QPointF toHook(-unit.y(), unit.x());
    return { a + toHook * hook, a, b, b + toHook * hook };
}

static void drawArrowHead(draw::Painter* painter, const PointF& from, const PointF& tip, double head)
{
    const double angle = std::atan2(tip.y() - from.y(), tip.x() - from.x());
    for (double side : { 0.45, -0.45 }) {
        const PointF wing(tip.x() - head * std::cos(angle + side), tip.y() - head * std::sin(angle + side));
        const PointF line[2] = { tip, wing };
        painter->drawPolyline(line, 2);
    }
}

static QPointF rotatedAround(const QPointF& p, const QPointF& c, double degrees)
{
    if (degrees == 0.0) {
        return p;
    }
    const double a = qDegreesToRadians(degrees);
    const double ca = std::cos(a);
    const double sa = std::sin(a);
    const QPointF d = p - c;
    return c + QPointF(d.x() * ca - d.y() * sa, d.x() * sa + d.y() * ca);
}

//! A regular polygon (or a star) in a rectangle, the first corner at the top
static std::vector<QPointF> polygonIn(const QRectF& r, int corners, bool star)
{
    std::vector<QPointF> pts;
    const QPointF c = r.center();
    const double rx = r.width() / 2;
    const double ry = r.height() / 2;
    const int n = star ? corners * 2 : corners;
    for (int k = 0; k < n; ++k) {
        const double a = -M_PI / 2 + 2 * M_PI * k / n;
        const double f = (star && (k % 2)) ? 0.45 : 1.0;
        pts.emplace_back(c.x() + rx * f * std::cos(a), c.y() + ry * f * std::sin(a));
    }
    pts.push_back(pts.front());
    return pts;
}

//! A speech bubble: the box in the top 80 %, the tail towards the bottom left
static std::vector<QPointF> calloutIn(const QRectF& r)
{
    const double bottom = r.top() + r.height() * 0.8;
    return { r.topLeft(), r.topRight(), QPointF(r.right(), bottom), QPointF(r.left() + r.width() * 0.4, bottom),
             QPointF(r.left() + r.width() * 0.15, r.bottom()), QPointF(r.left() + r.width() * 0.22, bottom),
             QPointF(r.left(), bottom), r.topLeft() };
}

//! A smooth curve through all the points (Catmull-Rom, as cubic Bezier segments); closed: back to the first
static draw::PainterPath splinePath(const std::vector<QPointF>& pts, bool closed, bool sharp = false)
{
    draw::PainterPath path;
    const int n = int(pts.size());
    if (n == 0) {
        return path;
    }
    path.moveTo(PointF::fromQPointF(pts.front()));
    if (n == 1) {
        return path;
    }
    if (sharp) {
        for (int k = 1; k < n; ++k) {
            path.lineTo(PointF::fromQPointF(pts[size_t(k)]));
        }
        if (closed) {
            path.closeSubpath();
        }
        return path;
    }
    auto at = [&](int k) -> QPointF {
        if (closed) {
            return pts[((k % n) + n) % n];
        }
        return pts[std::clamp(k, 0, n - 1)];
    };
    const int segments = closed ? n : n - 1;
    for (int k = 0; k < segments; ++k) {
        const QPointF p0 = at(k - 1);
        const QPointF p1 = at(k);
        const QPointF p2 = at(k + 1);
        const QPointF p3 = at(k + 2);
        const QPointF c1 = p1 + (p2 - p0) / 6.0;
        const QPointF c2 = p2 - (p3 - p1) / 6.0;
        path.cubicTo(PointF::fromQPointF(c1), PointF::fromQPointF(c2), PointF::fromQPointF(p2));
    }
    if (closed) {
        path.closeSubpath();
    }
    return path;
}

static double distanceToSegment(const QPointF& p, const QPointF& a, const QPointF& b, QPointF* foot = nullptr)
{
    const QPointF d = b - a;
    const double len2 = d.x() * d.x() + d.y() * d.y();
    double t = len2 > 0 ? ((p.x() - a.x()) * d.x() + (p.y() - a.y()) * d.y()) / len2 : 0.0;
    t = std::clamp(t, 0.0, 1.0);
    const QPointF f = a + d * t;
    if (foot) {
        *foot = f;
    }
    return QLineF(p, f).length();
}

static double nearestOf(const std::vector<double>& sorted, double v)
{
    auto it = std::lower_bound(sorted.begin(), sorted.end(), v);
    if (it == sorted.end()) {
        return sorted.back();
    }
    if (it == sorted.begin()) {
        return *it;
    }
    const double hi = *it;
    const double lo = *(it - 1);
    return (v - lo) <= (hi - v) ? lo : hi;
}


AnalysisService::AnalysisService(const modularity::ContextPtr& iocCtx)
    : Contextable(iocCtx)
{
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(SAVE_DELAY_MS);
    connect(&m_saveTimer, &QTimer::timeout, this, &AnalysisService::saveMyLayer);

    m_reloadTimer.setSingleShot(true);
    m_reloadTimer.setInterval(RELOAD_DELAY_MS);
    connect(&m_reloadTimer, &QTimer::timeout, this, &AnalysisService::reloadChangedLayers);

    // Layers written by the sync (the others') or by another window
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this]() { m_reloadTimer.start(); });
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, [this]() { m_reloadTimer.start(); });
}

void AnalysisService::init()
{
    {
        QSettings settings;
        m_gridVisible = settings.value(QStringLiteral("analysis/gridVisible"), false).toBool();
        m_snapToGrid = settings.value(QStringLiteral("analysis/snapToGrid"), false).toBool();
        m_gridSize = std::clamp(settings.value(QStringLiteral("analysis/gridSize"), 1.0).toDouble(), 0.1, 8.0);
        m_gridMusic = settings.value(QStringLiteral("analysis/gridMusic"), true).toBool();
    }

    globalContext()->currentProjectChanged().onNotify(this, [this]() {
        onProjectChanged();
    });
    if (driveService()) {
        // The account becomes known after the start: one's layer is the account's from then on
        driveService()->accountChanged().onNotify(this, [this]() {
            if (m_scorePath.isEmpty()) {
                return;
            }
            if (m_saveTimer.isActive()) {
                m_saveTimer.stop();
                saveMyLayer();
            }
            m_selectedId.clear();
            m_undo.clear();
            m_redo.clear();
            loadLayers();
            m_stateChanged.notify();
            m_repaintRequested.notify();
        });
    }
    onProjectChanged();
}

mu::engraving::Score* AnalysisService::score() const
{
    notation::INotationPtr notation = globalContext()->currentNotation();
    return notation ? notation->elements()->msScore() : nullptr;
}

double AnalysisService::spatium() const
{
    const engraving::Score* s = score();
    return s ? s->style().spatium() : 25.0;
}

// ---------------------------------------------------------------------------------------------------------------------
// State

bool AnalysisService::isAvailable() const
{
    return !m_scorePath.isEmpty() && score();
}

bool AnalysisService::isActive() const
{
    return m_active && isAvailable();
}

void AnalysisService::setActive(bool active)
{
    if (m_active == active) {
        return;
    }
    if (m_curving) {
        finishCurve(false);
    }
    m_active = active;
    m_drawing = false;
    m_moving = false;
    m_selectedId.clear();
    if (!active && m_saveTimer.isActive()) {
        m_saveTimer.stop();
        saveMyLayer();
    }
    m_stateChanged.notify();
    m_repaintRequested.notify();
}

async::Notification AnalysisService::stateChanged() const
{
    return m_stateChanged;
}

async::Notification AnalysisService::repaintRequested() const
{
    return m_repaintRequested;
}

IAnalysisService::Tool AnalysisService::tool() const
{
    return m_tool;
}

void AnalysisService::setTool(Tool tool)
{
    m_pointMode = 0;
    if (m_curving) {
        finishCurve(false);
    }
    m_tool = tool;
    if (tool != Tool::Select) {
        m_selectedId.clear();
        m_repaintRequested.notify();
    }
    m_stateChanged.notify();
}

QColor AnalysisService::color() const
{
    return m_color;
}

void AnalysisService::setColor(const QColor& color)
{
    m_color = color;
    m_stateChanged.notify();
}

double AnalysisService::lineWidth() const
{
    return m_width;
}

void AnalysisService::setLineWidth(double spatiums)
{
    m_width = spatiums;
    m_stateChanged.notify();
}

QString AnalysisService::symbol() const
{
    return m_symbol;
}

void AnalysisService::setSymbol(const QString& symbol)
{
    m_symbol = symbol;
    m_tool = Tool::Symbol;
    m_stateChanged.notify();
}

// ---------------------------------------------------------------------------------------------------------------------
// Layers

QString AnalysisService::authorName() const
{
    if (driveService() && !driveService()->accountName().isEmpty()) {
        return driveService()->accountName();
    }
    const QString saved = QSettings().value(AUTHOR_NAME_KEY).toString();
    if (!saved.isEmpty()) {
        return saved;
    }
    const QString user = qEnvironmentVariable("USERNAME", qEnvironmentVariable("USER"));
    return user.isEmpty() ? muse::qtrc("analysis", "Me") : user;
}

QString AnalysisService::accountAuthorId() const
{
    const QString email = driveService() ? driveService()->accountEmail().toLower() : QString();
    if (email.isEmpty()) {
        return QString();
    }
    return QString::fromLatin1(QCryptographicHash::hash(email.toUtf8(), QCryptographicHash::Sha1).toHex().left(8));
}

QString AnalysisService::deviceAuthorId() const
{
    // Chosen once on this device (from the Google account if it was known then)
    QSettings settings;
    QString id = settings.value(AUTHOR_ID_KEY).toString();
    if (id.isEmpty()) {
        id = accountAuthorId();
        if (id.isEmpty()) {
            id = QString::fromLatin1(QCryptographicHash::hash(QUuid::createUuid().toByteArray(), QCryptographicHash::Sha1).toHex().left(8));
        }
        settings.setValue(AUTHOR_ID_KEY, id);
    }
    return id;
}

QString AnalysisService::authorId() const
{
    // One layer per person: the Google account's, so that one's devices (phone, computer) share it. Without an
    // account, this device's.
    const QString account = accountAuthorId();
    return account.isEmpty() ? deviceAuthorId() : account;
}

bool AnalysisService::isMineId(const QString& id) const
{
    return id == authorId() || id == deviceAuthorId();
}

void AnalysisService::mergeOlderLayersOfMine()
{
    // A layer of mine under this device's older id (before the account was known): its objects move to the
    // account's layer, and its file goes (from Drive too, with the next sync)
    const QString primaryId = authorId();
    bool merged = false;
    for (auto it = m_layers.begin(); it != m_layers.end();) {
        if (!it->mine || it->id == primaryId) {
            ++it;
            continue;
        }
        Layer older = *it;
        it = m_layers.erase(it);

        Layer& primary = ensureMyLayer();
        for (const AnalysisObject& obj : older.file.objects) {
            const bool known = std::any_of(primary.file.objects.begin(), primary.file.objects.end(),
                                           [&](const AnalysisObject& o) { return o.id == obj.id; });
            if (!known) {
                primary.file.objects.push_back(obj);
            }
        }
        if (m_watcher.files().contains(older.path)) {
            m_watcher.removePath(older.path);
        }
        QFile::remove(older.path);
        LOGI() << "Analysis: layer " << older.id.toStdString() << " merged into " << primaryId.toStdString();
        merged = true;
        it = m_layers.begin(); // ensureMyLayer may have inserted
    }
    if (merged) {
        std::stable_sort(m_layers.begin(), m_layers.end(), [](const Layer& a, const Layer& b) { return a.mine && !b.mine; });
        scheduleSave();
    }
}

void AnalysisService::onProjectChanged()
{
    if (m_saveTimer.isActive()) {
        m_saveTimer.stop();
        saveMyLayer();
    }

    project::INotationProjectPtr project = globalContext()->currentProject();
    const QString path = project && !project->isNewlyCreated() ? project->path().toQString() : QString();

    m_active = false;
    m_drawing = false;
    m_moving = false;
    m_selectedId.clear();
    m_undo.clear();
    m_redo.clear();
    m_scorePath = path.endsWith(QStringLiteral(".mscz"), Qt::CaseInsensitive) ? path : QString();

    if (project) {
        // "Save as": the layers follow the new name from now on
        project->saveComplited().onReceive(this, [this](const io::path_t& newPath, project::SaveMode) {
            const QString p = newPath.toQString();
            if (p != m_scorePath && p.endsWith(QStringLiteral(".mscz"), Qt::CaseInsensitive)) {
                m_scorePath = p;
                for (Layer& layer : m_layers) {
                    if (layer.mine) {
                        layer.path = AnalysisLayerFile::pathFor(m_scorePath, layer.id);
                    }
                }
                saveMyLayer();
            }
        });
    }

    loadLayers();
    m_stateChanged.notify();
    m_repaintRequested.notify();
}

void AnalysisService::loadLayers()
{
    if (!m_watcher.files().isEmpty()) {
        m_watcher.removePaths(m_watcher.files());
    }
    if (!m_watcher.directories().isEmpty()) {
        m_watcher.removePaths(m_watcher.directories());
    }
    m_layers.clear();
    if (m_scorePath.isEmpty()) {
        return;
    }

    const QStringList hidden = QSettings().value(HIDDEN_LAYERS_KEY).toStringList();
    for (const QString& path : AnalysisLayerFile::pathsFor(m_scorePath)) {
        Layer layer;
        layer.path = path;
        QString error;
        if (!AnalysisLayerFile::load(path, layer.file, &error)) {
            LOGW() << "Analysis layer not read: " << path.toStdString() << ": " << error.toStdString();
            continue;
        }
        const QString name = QFileInfo(path).completeBaseName();
        layer.id = name.mid(name.lastIndexOf('.') + 1);
        layer.mine = isMineId(layer.id);
        layer.visible = layer.mine || !hidden.contains(layer.id);
        m_layers.push_back(layer);
        m_watcher.addPath(path);
    }
    m_watcher.addPath(QFileInfo(m_scorePath).absolutePath());

    // Mine first
    std::stable_sort(m_layers.begin(), m_layers.end(), [](const Layer& a, const Layer& b) { return a.mine && !b.mine; });
    mergeOlderLayersOfMine();
}

void AnalysisService::reloadChangedLayers()
{
    if (m_scorePath.isEmpty() || m_saving) {
        return;
    }

    const QStringList hidden = QSettings().value(HIDDEN_LAYERS_KEY).toStringList();
    bool any = false;
    for (const QString& path : AnalysisLayerFile::pathsFor(m_scorePath)) {
        const QString name = QFileInfo(path).completeBaseName();
        const QString id = name.mid(name.lastIndexOf('.') + 1);
        auto it = std::find_if(m_layers.begin(), m_layers.end(), [&](const Layer& l) { return l.id == id; });

        AnalysisLayerFile file;
        if (!AnalysisLayerFile::load(path, file)) {
            continue;
        }
        if (it == m_layers.end()) {
            Layer layer;
            layer.id = id;
            layer.path = path;
            layer.file = file;
            layer.mine = isMineId(id);
            layer.visible = layer.mine || !hidden.contains(id);
            m_layers.push_back(layer);
            any = true;
        } else if (file.modified > it->file.modified && !(it->mine && m_saveTimer.isActive())) {
            // Newer: from the sync, or from another window (for mine)
            it->file = file;
            any = true;
        }
        if (!m_watcher.files().contains(path)) {
            m_watcher.addPath(path);
        }
    }

    if (any) {
        std::stable_sort(m_layers.begin(), m_layers.end(), [](const Layer& a, const Layer& b) { return a.mine && !b.mine; });
        mergeOlderLayersOfMine();
        m_stateChanged.notify();
        m_repaintRequested.notify();
    }
}

AnalysisService::Layer* AnalysisService::myLayer()
{
    const QString id = authorId();
    for (Layer& layer : m_layers) {
        if (layer.mine && layer.id == id) {
            return &layer;
        }
    }
    return nullptr;
}

const AnalysisService::Layer* AnalysisService::myLayer() const
{
    const QString id = authorId();
    for (const Layer& layer : m_layers) {
        if (layer.mine && layer.id == id) {
            return &layer;
        }
    }
    return nullptr;
}

AnalysisService::Layer& AnalysisService::ensureMyLayer()
{
    if (Layer* mine = myLayer()) {
        return *mine;
    }
    Layer layer;
    layer.id = authorId();
    layer.path = AnalysisLayerFile::pathFor(m_scorePath, layer.id);
    layer.mine = true;
    layer.file.authorId = layer.id;
    layer.file.authorName = authorName();
    m_layers.insert(m_layers.begin(), layer);
    return m_layers.front();
}

QList<IAnalysisService::LayerInfo> AnalysisService::layers() const
{
    QList<LayerInfo> result;
    for (const Layer& layer : m_layers) {
        LayerInfo info;
        info.id = layer.id;
        info.author = layer.file.authorName.isEmpty() ? layer.id : layer.file.authorName;
        info.mine = layer.mine;
        info.visible = layer.visible;
        info.objectCount = int(layer.file.objects.size());
        result << info;
    }
    return result;
}

void AnalysisService::setLayerVisible(const QString& layerId, bool visible)
{
    QSettings settings;
    QStringList hidden = settings.value(HIDDEN_LAYERS_KEY).toStringList();
    hidden.removeAll(layerId);
    if (!visible) {
        hidden << layerId;
    }
    settings.setValue(HIDDEN_LAYERS_KEY, hidden);

    for (Layer& layer : m_layers) {
        if (layer.id == layerId) {
            layer.visible = visible;
        }
    }
    m_stateChanged.notify();
    m_repaintRequested.notify();
}

void AnalysisService::scheduleSave()
{
    m_saveTimer.start();
}

void AnalysisService::saveMyLayer()
{
    Layer* mine = myLayer();
    if (!mine || m_scorePath.isEmpty()) {
        return;
    }

    mine->file.authorId = mine->id;
    mine->file.authorName = authorName();
    mine->file.modified = QDateTime::currentDateTimeUtc();

    m_saving = true;
    QString error;
    if (mine->file.objects.empty()) {
        // Nothing left: no file (and the empty layer goes from Drive with the next sync)
        QFile::remove(mine->path);
    } else if (!mine->file.save(mine->path, &error)) {
        LOGE() << "Analysis layer not saved: " << error.toStdString();
    }
    m_saving = false;
    if (!m_watcher.files().contains(mine->path) && QFileInfo::exists(mine->path)) {
        m_watcher.addPath(mine->path);
    }

    // Shared with the score's Drive folder
    if (driveService() && driveService()->isAvailable()) {
        const QString root = QDir::cleanPath(driveService()->rootPath().toQString()) + "/";
        if (QDir::cleanPath(mine->path).startsWith(root)) {
            QTimer::singleShot(SYNC_AFTER_SAVE_MS, this, [this]() {
                if (driveService()) {
                    driveService()->sync();
                }
            });
        }
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Anchors

bool AnalysisService::anchorAt(const PointF& canvasPos, AnalysisObject& obj, QPointF& origin) const
{
    const engraving::Score* s = score();
    if (!s) {
        return false;
    }

    engraving::Measure* measure = s->searchMeasure(canvasPos);
    if (!measure) {
        // Off the staves (a margin): the nearest measure
        double best = std::numeric_limits<double>::max();
        for (engraving::Measure* m = s->firstMeasure(); m; m = m->nextMeasure()) {
            if (!m->system()) {
                continue;
            }
            const RectF r = m->canvasBoundingRect();
            const double dx = std::max({ r.left() - canvasPos.x(), 0.0, canvasPos.x() - r.right() });
            const double dy = std::max({ r.top() - canvasPos.y(), 0.0, canvasPos.y() - r.bottom() });
            const double d = dx * dx + dy * dy;
            if (d < best) {
                best = d;
                measure = m;
            }
        }
    }
    if (!measure || !measure->system()) {
        return false;
    }

    const engraving::System* system = measure->system();
    engraving::staff_idx_t staff = system->searchStaff(canvasPos.y() - system->canvasPos().y());
    if (staff == muse::nidx || staff >= s->nstaves()) {
        staff = 0;
    }

    obj.tickNum = measure->tick().numerator();
    obj.tickDen = measure->tick().denominator();
    obj.staff = int(staff);

    const std::optional<QPointF> o = originOf(obj);
    if (!o) {
        return false;
    }
    origin = *o;
    return true;
}

std::optional<QPointF> AnalysisService::originOf(const AnalysisObject& obj) const
{
    const engraving::Score* s = score();
    if (!s) {
        return std::nullopt;
    }

    engraving::Measure* measure = s->tick2measure(engraving::Fraction(obj.tickNum, obj.tickDen));
    if (!measure || !measure->system()) {
        return std::nullopt; // the measure is gone: the object is not shown (and is kept)
    }

    const engraving::System* system = measure->system();
    size_t staff = obj.staff >= 0 && size_t(obj.staff) < s->nstaves() ? size_t(obj.staff) : 0;
    engraving::SysStaff* sysStaff = system->staff(staff);
    if (!sysStaff || !sysStaff->show()) {
        sysStaff = system->staff(0);
    }

    const PointF measurePos = measure->canvasPos();
    const double y = system->canvasPos().y() + (sysStaff ? sysStaff->y() : 0.0);
    return QPointF(measurePos.x(), y);
}

std::vector<QPointF> AnalysisService::canvasPoints(const AnalysisObject& obj) const
{
    std::vector<QPointF> result;
    const std::optional<QPointF> origin = originOf(obj);
    if (!origin) {
        return result;
    }
    const double sp = spatium();
    result.reserve(obj.points.size());
    for (const QPointF& p : obj.points) {
        result.push_back(*origin + p * sp);
    }
    return result;
}

QRectF AnalysisService::canvasBounds(const AnalysisObject& obj) const
{
    const std::vector<QPointF> points = canvasPoints(obj);
    if (points.empty()) {
        return QRectF();
    }
    const double sp = spatium();

    if (obj.shape == AnalysisObject::Shape::Text || obj.shape == AnalysisObject::Shape::Symbol) {
        const double h = obj.textSize * sp;
        const QStringList lines = obj.text.split('\n');
        int longest = 1;
        for (const QString& l : lines) {
            longest = std::max(longest, int(l.size()));
        }
        const double w = longest * h * TEXT_CHAR_WIDTH;
        return QRectF(points.front(), QSizeF(w, h * (1.0 + TEXT_LINE_HEIGHT * (lines.size() - 1))));
    }

    std::vector<QPointF> all = points;
    if (obj.shape == AnalysisObject::Shape::Curve && points.size() >= 2) {
        QPointF c1, c2;
        curveControls(points.front(), points.back(), c1, c2);
        all.push_back((points.front() + c1 * 3 + c2 * 3 + points.back()) / 8); // the middle of the arc
    } else if (obj.shape == AnalysisObject::Shape::Bracket && points.size() >= 2) {
        all = bracketPoints(points.front(), points.back(), 0.8 * sp);
    }

    QRectF r(all.front(), QSizeF(0, 0));
    for (const QPointF& p : all) {
        r = r.united(QRectF(p, QSizeF(0, 0)));
    }
    return r.normalized();
}

QString AnalysisService::hitTest(const PointF& pos) const
{
    const Layer* mine = myLayer();
    if (!mine) {
        LOGI() << "Analysis: nothing of mine to pick (layers: " << m_layers.size() << ", my id " << authorId().toStdString() << ")";
        return QString();
    }
    const double tolerance = HIT_TOLERANCE_SP * spatium();
    for (auto it = mine->file.objects.rbegin(); it != mine->file.objects.rend(); ++it) {
        const QRectF bounds = canvasBounds(*it);
        const QRectF r = bounds.adjusted(-tolerance, -tolerance, tolerance, tolerance);
        // In the object's own (unrotated) frame
        if (r.contains(rotatedAround(toQ(pos), bounds.center(), -it->rotation))) {
            return it->id;
        }
    }
    return QString();
}

// ---------------------------------------------------------------------------------------------------------------------
// Editing

QString AnalysisService::newId() const
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces).left(13);
}

AnalysisObject::Shape AnalysisService::shapeForTool() const
{
    switch (m_tool) {
    case Tool::Line: return AnalysisObject::Shape::Line;
    case Tool::Arrow: return AnalysisObject::Shape::Arrow;
    case Tool::Circle: return AnalysisObject::Shape::Circle;
    case Tool::Rectangle: return AnalysisObject::Shape::Rectangle;
    case Tool::Highlight: return AnalysisObject::Shape::Highlight;
    case Tool::Triangle: return AnalysisObject::Shape::Triangle;
    case Tool::DoubleArrow: return AnalysisObject::Shape::DoubleArrow;
    case Tool::Curve: return AnalysisObject::Shape::Curve;
    case Tool::Bracket: return AnalysisObject::Shape::Bracket;
    case Tool::Diamond: return AnalysisObject::Shape::Diamond;
    case Tool::Pentagon: return AnalysisObject::Shape::Pentagon;
    case Tool::Hexagon: return AnalysisObject::Shape::Hexagon;
    case Tool::Star: return AnalysisObject::Shape::Star;
    case Tool::Callout: return AnalysisObject::Shape::Callout;
    case Tool::CurvedArrow: return AnalysisObject::Shape::CurvedArrow;
    case Tool::Cross: return AnalysisObject::Shape::Cross;
    case Tool::Spline: return AnalysisObject::Shape::Spline;
    case Tool::Text: return AnalysisObject::Shape::Text;
    case Tool::Symbol: return AnalysisObject::Shape::Symbol;
    default: return AnalysisObject::Shape::Pen;
    }
}

void AnalysisService::pushUndo()
{
    m_undo.push_back(ensureMyLayer().file.objects);
    m_redo.clear();
}

void AnalysisService::changed()
{
    scheduleSave();
    m_stateChanged.notify();
    m_repaintRequested.notify();
}

bool AnalysisService::canUndo() const
{
    return !m_undo.empty();
}

bool AnalysisService::canRedo() const
{
    return !m_redo.empty();
}

void AnalysisService::undo()
{
    if (m_undo.empty()) {
        return;
    }
    Layer& mine = ensureMyLayer();
    m_redo.push_back(mine.file.objects);
    mine.file.objects = m_undo.back();
    m_undo.pop_back();
    m_selectedId.clear();
    changed();
}

void AnalysisService::redo()
{
    if (m_redo.empty()) {
        return;
    }
    Layer& mine = ensureMyLayer();
    m_undo.push_back(mine.file.objects);
    mine.file.objects = m_redo.back();
    m_redo.pop_back();
    m_selectedId.clear();
    changed();
}

bool AnalysisService::hasSelection() const
{
    return !m_selectedId.isEmpty();
}

void AnalysisService::deleteSelection()
{
    Layer* mine = myLayer();
    if (!mine || m_selectedId.isEmpty()) {
        return;
    }
    pushUndo();
    auto& objects = mine->file.objects;
    objects.erase(std::remove_if(objects.begin(), objects.end(), [this](const AnalysisObject& o) { return o.id == m_selectedId; }),
                  objects.end());
    m_selectedId.clear();
    changed();
}

void AnalysisService::copySelection()
{
    const Layer* mine = myLayer();
    if (!mine || m_selectedId.isEmpty()) {
        return;
    }
    for (const AnalysisObject& o : mine->file.objects) {
        if (o.id == m_selectedId) {
            m_clipboard = o;
            m_pasteCount = 0;
            m_stateChanged.notify();
            return;
        }
    }
}

void AnalysisService::cutSelection()
{
    copySelection();
    if (m_clipboard) {
        deleteSelection();
    }
}

bool AnalysisService::canPaste() const
{
    return m_clipboard.has_value() && isAvailable();
}

void AnalysisService::paste()
{
    if (!canPaste()) {
        return;
    }
    AnalysisObject obj = *m_clipboard;
    obj.id = newId();
    if (obj.points.empty()) {
        return;
    }

    bool placed = false;
    if (m_pasteAt) {
        // The first point of the copy where the tap was, anchored to the measure and staff there
        QPointF origin;
        AnalysisObject anchored = obj;
        if (anchorAt(PointF::fromQPointF(*m_pasteAt), anchored, origin)) {
            const double sp = spatium();
            const QPointF target = (*m_pasteAt - origin) / sp;
            const QPointF delta = target - obj.points.front();
            for (QPointF& p : anchored.points) {
                p += delta;
            }
            obj = anchored;
            placed = true;
        }
        m_pasteAt.reset();
        m_pasteCount = 0;
    }
    if (!placed) {
        // Next to the original (same anchor), a bit further at each paste
        ++m_pasteCount;
        const QPointF delta(1.5 * m_pasteCount, 1.5 * m_pasteCount);
        for (QPointF& p : obj.points) {
            p += delta;
        }
    }

    pushUndo();
    ensureMyLayer().file.objects.push_back(obj);
    m_selectedId = obj.id;
    changed();
}

void AnalysisService::clearMyLayer()
{
    Layer* mine = myLayer();
    if (!mine || mine->file.objects.empty()) {
        return;
    }
    pushUndo();
    mine->file.objects.clear();
    m_selectedId.clear();
    changed();
}

async::Notification AnalysisService::textRequested() const
{
    return m_textRequested;
}

void AnalysisService::addText(const QString& text)
{
    const QString clean = text.trimmed();
    if (clean.isEmpty() || !isActive()) {
        return;
    }
    AnalysisObject obj;
    QPointF origin;
    if (!anchorAt(m_textPos, obj, origin)) {
        return;
    }
    obj.id = newId();
    obj.shape = AnalysisObject::Shape::Text;
    obj.color = m_color;
    obj.text = clean;
    obj.textSize = TEXT_SIZE_SP;
    // The tap is the middle of the first line
    obj.points.push_back((toQ(m_textPos) - origin) / spatium() - QPointF(0, TEXT_SIZE_SP / 2));

    pushUndo();
    ensureMyLayer().file.objects.push_back(obj);
    changed();
}

bool AnalysisService::pointerPress(const PointF& pos)
{
    if (!isActive()) {
        return false;
    }

    switch (m_tool) {
    case Tool::Select: {
        // The add / remove points mode of the selected curve
        if (m_pointMode != 0 && pointModeTap(toQ(pos))) {
            return true;
        }

        // Double tap on a curve: a point more on the line, or a point less
        if (editPointsGesture(toQ(pos))) {
            return true;
        }

        // A point of the selected curve: move it alone (as "Edit points")
        if (const AnalysisObject* sel = selectedObject(); sel && sel->shape == AnalysisObject::Shape::Spline) {
            const std::vector<QPointF> pts = canvasPoints(*sel);
            const QPointF center = canvasBounds(*sel).center();
            const double radius = std::max(HANDLE_SP * 1.6, 1.0) * spatium();
            for (size_t k = 0; k < pts.size(); ++k) {
                if (QLineF(rotatedAround(pts[k], center, sel->rotation), toQ(pos)).length() <= radius) {
                    m_handle = Handle::Point;
                    m_editPoint = int(k);
                    m_gestureOriginal = *sel;
                    m_gestureBounds = canvasBounds(*sel);
                    m_gesturePress = toQ(pos);
                    return true;
                }
            }
        }

        // A handle of the selected object: resize or rotate it
        if (const AnalysisObject* sel = selectedObject()) {
            const Handle h = handleAt(toQ(pos));
            if (h != Handle::None) {
                m_handle = h;
                m_gestureOriginal = *sel;
                m_gestureBounds = canvasBounds(*sel);
                m_gesturePress = toQ(pos);
                return true;
            }
        }

        const QString before = m_selectedId;
        m_selectedId = hitTest(pos);
        if (m_selectedId != before) {
            m_pointMode = 0;
        }
        if (m_selectedId.isEmpty()) {
            m_pasteAt = toQ(pos); // where Paste puts the copy
        }
        if (!m_selectedId.isEmpty()) {
            const Layer* mine = myLayer();
            for (const AnalysisObject& o : mine->file.objects) {
                if (o.id == m_selectedId) {
                    m_moveOriginalPoints = o.points;
                    m_moveOriginalBounds = canvasBounds(o);
                }
            }
            m_moving = true;
            m_moveStart = toQ(pos);
        }
        m_stateChanged.notify();
        m_repaintRequested.notify();
        return true;
    }
    case Tool::Eraser: {
        m_selectedId = hitTest(pos);
        deleteSelection();
        return true;
    }
    case Tool::Spline: {
        const QPointF canvas = snapped(toQ(pos));
        if (!m_curving) {
            m_draft = AnalysisObject();
            if (!anchorAt(PointF::fromQPointF(canvas), m_draft, m_draftOrigin)) {
                return true;
            }
            m_draft.id = newId();
            m_draft.shape = AnalysisObject::Shape::Spline;
            m_draft.color = m_color;
            m_draft.width = m_width;
            m_draft.points = { (canvas - m_draftOrigin) / spatium() };
            m_curving = true;
            m_drawing = true;
            m_curveDragging = true;
            m_stateChanged.notify();
            m_repaintRequested.notify();
            return true;
        }
        const double sp = spatium();
        const double near = std::max(1.0, HANDLE_SP * 1.6) * sp;
        const QPointF first = m_draftOrigin + m_draft.points.front() * sp;
        const QPointF last = m_draftOrigin + m_draft.points.back() * sp;
        if (m_draft.points.size() >= 3 && QLineF(first, canvas).length() <= near) {
            finishCurve(true); // back to the start: closed
            return true;
        }
        if (QLineF(last, canvas).length() <= near * 0.8) {
            finishCurve(false); // the last point again: done
            return true;
        }
        m_draft.points.push_back((canvas - m_draftOrigin) / sp);
        m_curveDragging = true;
        m_repaintRequested.notify();
        return true;
    }
    case Tool::Text:
    case Tool::Symbol:
        return true; // on release
    case Tool::Pen:
    case Tool::Line:
    case Tool::Arrow:
    case Tool::Circle:
    case Tool::Rectangle:
    case Tool::Highlight:
    case Tool::Triangle:
    case Tool::DoubleArrow:
    case Tool::Curve:
    case Tool::Bracket:
    case Tool::Diamond:
    case Tool::Pentagon:
    case Tool::Hexagon:
    case Tool::Star:
    case Tool::Callout:
    case Tool::CurvedArrow:
    case Tool::Cross: {
        m_draft = AnalysisObject();
        if (!anchorAt(pos, m_draft, m_draftOrigin)) {
            return true;
        }
        m_draft.id = newId();
        m_draft.shape = shapeForTool();
        m_draft.color = m_color;
        m_draft.width = m_width;
        const QPointF canvas = m_draft.shape == AnalysisObject::Shape::Pen ? toQ(pos) : snapped(toQ(pos));
        const QPointF p = (canvas - m_draftOrigin) / spatium();
        m_draft.points = { p, p };
        if (m_draft.shape == AnalysisObject::Shape::Pen) {
            m_draft.points.pop_back();
        }
        m_drawing = true;
        return true;
    }
    }
    return true;
}

bool AnalysisService::pointerMove(const PointF& pos)
{
    if (!isActive()) {
        return false;
    }

    const double sp = spatium();
    if (m_handle != Handle::None) {
        applyHandleDrag(toQ(pos));
        m_repaintRequested.notify();
        return true;
    }

    if (m_curving && !m_curveDragging) {
        return true;
    }

    if (m_drawing) {
        const QPointF canvas = m_draft.shape == AnalysisObject::Shape::Pen ? toQ(pos) : snapped(toQ(pos));
        const QPointF p = (canvas - m_draftOrigin) / sp;
        if (m_draft.shape == AnalysisObject::Shape::Pen) {
            if (QLineF(m_draft.points.back(), p).length() >= PEN_MIN_STEP_SP) {
                m_draft.points.push_back(p);
            }
        } else {
            m_draft.points.back() = p;
        }
        m_repaintRequested.notify();
        return true;
    }

    if (m_moving) {
        Layer* mine = myLayer();
        QPointF canvasDelta = toQ(pos) - m_moveStart;
        if (m_snapToGrid) {
            // The edge or the centre nearest to a grid line, in each direction (as a presentation program)
            const QRectF b = m_moveOriginalBounds.translated(canvasDelta);
            const QPointF near = b.center();
            double bestX = std::numeric_limits<double>::max();
            double bestY = std::numeric_limits<double>::max();
            double dx = 0;
            double dy = 0;
            for (double x : { b.left(), b.center().x(), b.right() }) {
                const double d = snapX(x, near) - x;
                if (std::abs(d) < bestX) {
                    bestX = std::abs(d);
                    dx = d;
                }
            }
            for (double y : { b.top(), b.center().y(), b.bottom() }) {
                const double d = snapY(y, near) - y;
                if (std::abs(d) < bestY) {
                    bestY = std::abs(d);
                    dy = d;
                }
            }
            canvasDelta += QPointF(dx, dy);
        }
        const QPointF delta = canvasDelta / sp;
        for (AnalysisObject& o : mine->file.objects) {
            if (o.id == m_selectedId) {
                for (size_t i = 0; i < o.points.size() && i < m_moveOriginalPoints.size(); ++i) {
                    o.points[i] = m_moveOriginalPoints[i] + delta;
                }
            }
        }
        m_repaintRequested.notify();
        return true;
    }

    return true;
}

bool AnalysisService::pointerRelease(const PointF& pos)
{
    if (!isActive()) {
        return false;
    }

    const double sp = spatium();

    if (m_curving) {
        m_curveDragging = false;
        return true;
    }

    if (m_drawing) {
        m_drawing = false;
        bool keep = false;
        if (m_draft.shape == AnalysisObject::Shape::Pen) {
            keep = m_draft.points.size() >= 2;
        } else {
            keep = QLineF(m_draft.points.front(), m_draft.points.back()).length() >= MIN_SHAPE_SP;
        }
        if (keep) {
            pushUndo();
            ensureMyLayer().file.objects.push_back(m_draft);
            changed();
        } else {
            m_repaintRequested.notify();
        }
        return true;
    }

    if (m_handle != Handle::None) {
        m_handle = Handle::None;
        const AnalysisObject* sel = selectedObject();
        if (sel && QLineF(toQ(pos), m_gesturePress).length() > 0.05 * sp) {
            // The undo step is the state before the gesture
            std::vector<AnalysisObject> before = myLayer()->file.objects;
            for (AnalysisObject& o : before) {
                if (o.id == m_gestureOriginal.id) {
                    o = m_gestureOriginal;
                }
            }
            m_undo.push_back(before);
            m_redo.clear();
            changed();
        } else {
            m_repaintRequested.notify();
        }
        return true;
    }

    if (m_moving) {
        m_moving = false;
        const QPointF delta = (toQ(pos) - m_moveStart) / sp;
        if (QLineF(QPointF(), delta).length() > 0.05) {
            // The undo step is the state before the move
            Layer* mine = myLayer();
            std::vector<AnalysisObject> before = mine->file.objects;
            for (AnalysisObject& o : before) {
                if (o.id == m_selectedId) {
                    o.points = m_moveOriginalPoints;
                }
            }
            m_undo.push_back(before);
            m_redo.clear();
            changed();
        }
        return true;
    }

    if (m_tool == Tool::Text) {
        m_textPos = pos;
        m_textRequested.notify();
        return true;
    }

    if (m_tool == Tool::Symbol && !m_symbol.isEmpty()) {
        AnalysisObject obj;
        QPointF origin;
        if (anchorAt(pos, obj, origin)) {
            obj.id = newId();
            obj.shape = AnalysisObject::Shape::Symbol;
            obj.color = m_color;
            obj.text = m_symbol;
            obj.textSize = SYMBOL_SIZE_SP;
            // Centred on the tap
            obj.points.push_back((toQ(pos) - origin) / sp - QPointF(SYMBOL_SIZE_SP * 0.3, SYMBOL_SIZE_SP / 2));
            pushUndo();
            ensureMyLayer().file.objects.push_back(obj);
            changed();
        }
        return true;
    }

    return true;
}

bool AnalysisService::keyPress(int key, Qt::KeyboardModifiers modifiers)
{
    if (!isActive()) {
        return false;
    }
    if (m_curving && (key == Qt::Key_Return || key == Qt::Key_Enter || key == Qt::Key_Escape)) {
        finishCurve(false);
        return true;
    }
    if (m_pointMode != 0 && key == Qt::Key_Escape) {
        setPointMode(0);
        return true;
    }
    if (m_curving && key == Qt::Key_Backspace) {
        // The last point off
        if (m_draft.points.size() > 1) {
            m_draft.points.pop_back();
        } else {
            m_curving = false;
            m_drawing = false;
            m_stateChanged.notify();
        }
        m_repaintRequested.notify();
        return true;
    }
    if (key == Qt::Key_Delete || key == Qt::Key_Backspace) {
        deleteSelection();
        return true;
    }
    if (key == Qt::Key_Escape) {
        m_drawing = false;
        m_moving = false;
        m_selectedId.clear();
        m_stateChanged.notify();
        m_repaintRequested.notify();
        return true;
    }
    if (key == Qt::Key_Z && (modifiers & Qt::ControlModifier)) {
        (modifiers & Qt::ShiftModifier) ? redo() : undo();
        return true;
    }
    if (key == Qt::Key_Y && (modifiers & Qt::ControlModifier)) {
        redo();
        return true;
    }
    if (modifiers & Qt::ControlModifier) {
        if (key == Qt::Key_C && hasSelection()) {
            copySelection();
            return true;
        }
        if (key == Qt::Key_X && hasSelection()) {
            cutSelection();
            return true;
        }
        if (key == Qt::Key_V && canPaste()) {
            paste();
            return true;
        }
    }
    return false;
}

// ---------------------------------------------------------------------------------------------------------------------
// Painting


void AnalysisService::paintObject(draw::Painter* painter, const AnalysisObject& obj, bool selected) const
{
    const std::vector<QPointF> qpoints = canvasPoints(obj);
    if (qpoints.empty()) {
        return;
    }
    std::vector<PointF> points;
    points.reserve(qpoints.size());
    for (const QPointF& p : qpoints) {
        points.push_back(PointF::fromQPointF(p));
    }

    const double sp = spatium();
    Q_UNUSED(selected) // the selection is drawn on top, in paint()

    // Rotation: around the centre of the (unrotated) bounds
    painter->save();
    if (obj.rotation != 0.0) {
        const QPointF c = canvasBounds(obj).center();
        painter->translate(c.x(), c.y());
        painter->rotate(obj.rotation);
        painter->translate(-c.x(), -c.y());
    }

    QColor lineColor = obj.color;
    lineColor.setAlphaF(lineColor.alphaF() * obj.opacity);
    const Color color = Color::fromQColor(lineColor);
    const draw::PenStyle style = obj.dash == AnalysisObject::Dash::Dashed ? draw::PenStyle::DashLine
                                 : obj.dash == AnalysisObject::Dash::Dotted ? draw::PenStyle::DotLine
                                 : draw::PenStyle::SolidLine;
    draw::Pen pen(color, std::max(0.5, obj.width * sp), style, draw::PenCapStyle::RoundCap, draw::PenJoinStyle::RoundJoin);
    painter->setPen(pen);
    if (obj.fill.isValid() && obj.canFill()) {
        QColor fill = obj.fill;
        fill.setAlphaF(fill.alphaF() * obj.opacity);
        painter->setBrush(draw::Brush(Color::fromQColor(fill)));
    } else {
        painter->setBrush(draw::BrushStyle::NoBrush);
    }

    auto polygon = [painter](const std::vector<QPointF>& q) {
        std::vector<PointF> pts;
        pts.reserve(q.size());
        for (const QPointF& p : q) {
            pts.push_back(PointF::fromQPointF(p));
        }
        painter->drawPolygon(pts.data(), pts.size());
    };
    const QRectF box = QRectF(qpoints.front(), qpoints.back()).normalized();

    switch (obj.shape) {
    case AnalysisObject::Shape::Pen:
        painter->drawPolyline(points.data(), points.size());
        break;
    case AnalysisObject::Shape::Line:
    case AnalysisObject::Shape::Arrow: {
        const PointF a = points.front();
        const PointF b = points.back();
        painter->drawPolyline(points.data(), 2);
        if (obj.shape == AnalysisObject::Shape::Arrow) {
            drawArrowHead(painter, a, b, std::max(0.8 * sp, obj.width * sp * 4));
        }
        break;
    }
    case AnalysisObject::Shape::Circle: {
        const RectF r = RectF(points.front(), points.back()).normalized();
        painter->drawEllipse(r);
        break;
    }
    case AnalysisObject::Shape::Rectangle: {
        const RectF r = RectF(points.front(), points.back()).normalized();
        painter->drawRoundedRect(r, 0.15 * sp, 0.15 * sp);
        break;
    }
    case AnalysisObject::Shape::Highlight: {
        const RectF r = RectF(points.front(), points.back()).normalized();
        QColor tint = obj.fill.isValid() ? obj.fill : obj.color;
        tint.setAlphaF(0.28 * obj.opacity);
        const Color fill = Color::fromQColor(tint);
        painter->setNoPen();
        painter->setBrush(draw::Brush(fill));
        painter->drawRoundedRect(r, 0.2 * sp, 0.2 * sp);
        painter->setBrush(draw::BrushStyle::NoBrush);
        painter->setPen(pen);
        break;
    }
    case AnalysisObject::Shape::Triangle: {
        const RectF r = RectF(points.front(), points.back()).normalized();
        polygon({ QPointF(r.center().x(), r.top()), QPointF(r.right(), r.bottom()), QPointF(r.left(), r.bottom()) });
        break;
    }
    case AnalysisObject::Shape::Diamond:
        polygon({ QPointF(box.center().x(), box.top()), QPointF(box.right(), box.center().y()),
                  QPointF(box.center().x(), box.bottom()), QPointF(box.left(), box.center().y()) });
        break;
    case AnalysisObject::Shape::Pentagon:
        polygon(polygonIn(box, 5, false));
        break;
    case AnalysisObject::Shape::Hexagon:
        polygon(polygonIn(box, 6, false));
        break;
    case AnalysisObject::Shape::Star:
        polygon(polygonIn(box, 5, true));
        break;
    case AnalysisObject::Shape::Callout:
        polygon(calloutIn(box));
        break;
    case AnalysisObject::Shape::CurvedArrow: {
        QPointF c1, c2;
        curveControls(qpoints.front(), qpoints.back(), c1, c2);
        draw::PainterPath path;
        path.moveTo(points.front());
        path.cubicTo(PointF::fromQPointF(c1), PointF::fromQPointF(c2), points.back());
        painter->setBrush(draw::BrushStyle::NoBrush);
        painter->drawPath(path);
        drawArrowHead(painter, PointF::fromQPointF(c2), points.back(), std::max(0.8 * sp, obj.width * sp * 4));
        break;
    }
    case AnalysisObject::Shape::Spline: {
        if (!obj.closed) {
            painter->setBrush(draw::BrushStyle::NoBrush);
        }
        painter->drawPath(splinePath(qpoints, obj.closed, obj.sharp));
        break;
    }
    case AnalysisObject::Shape::Cross: {
        const PointF a[2] = { PointF::fromQPointF(box.topLeft()), PointF::fromQPointF(box.bottomRight()) };
        const PointF b[2] = { PointF::fromQPointF(box.topRight()), PointF::fromQPointF(box.bottomLeft()) };
        painter->drawPolyline(a, 2);
        painter->drawPolyline(b, 2);
        break;
    }
    case AnalysisObject::Shape::DoubleArrow: {
        const PointF a = points.front();
        const PointF b = points.back();
        painter->drawPolyline(points.data(), 2);
        const double head = std::max(0.8 * sp, obj.width * sp * 4);
        drawArrowHead(painter, a, b, head);
        drawArrowHead(painter, b, a, head);
        break;
    }
    case AnalysisObject::Shape::Curve: {
        QPointF c1, c2;
        curveControls(qpoints.front(), qpoints.back(), c1, c2);
        draw::PainterPath path;
        path.moveTo(points.front());
        path.cubicTo(PointF::fromQPointF(c1), PointF::fromQPointF(c2), points.back());
        painter->drawPath(path);
        break;
    }
    case AnalysisObject::Shape::Bracket: {
        const std::vector<QPointF> q = bracketPoints(qpoints.front(), qpoints.back(), 0.8 * sp);
        std::vector<PointF> b;
        for (const QPointF& p : q) {
            b.push_back(PointF::fromQPointF(p));
        }
        painter->drawPolyline(b.data(), b.size());
        break;
    }
    case AnalysisObject::Shape::Text:
    case AnalysisObject::Shape::Symbol: {
        const QString family = obj.fontFamily.isEmpty() || obj.shape == AnalysisObject::Shape::Symbol
                               ? QStringLiteral("Edwin") : obj.fontFamily;
        draw::Font font(draw::Font::FontFamily(String::fromQString(family)), draw::Font::Type::Text);
        const double heightCanvas = obj.textSize * sp;
        // The painter scales point sizes from the engraving's 1200 DPI
        font.setPointSizeF(heightCanvas * 72.0 / 1200.0);
        font.setBold(obj.bold);
        font.setItalic(obj.italic);
        font.setUnderline(obj.underline);
        painter->setFont(font);

        const QStringList lines = obj.text.split('\n');
        const QRectF b = canvasBounds(obj);
        for (int k = 0; k < lines.size(); ++k) {
            const double lineWidth = lines.at(k).size() * heightCanvas * TEXT_CHAR_WIDTH;
            double x = b.left();
            if (obj.align == AnalysisObject::Align::Center) {
                x = b.center().x() - lineWidth / 2;
            } else if (obj.align == AnalysisObject::Align::Right) {
                x = b.right() - lineWidth;
            }
            const PointF baseline(x, points.front().y() + heightCanvas * (0.8 + TEXT_LINE_HEIGHT * k));
            painter->drawText(baseline, String::fromQString(lines.at(k)));
        }
        break;
    }
    }

    painter->restore();
}

bool AnalysisService::curveInProgress() const
{
    return m_curving;
}

void AnalysisService::finishCurve(bool close)
{
    if (!m_curving) {
        return;
    }
    m_curving = false;
    m_curveDragging = false;
    m_drawing = false;
    if (m_draft.points.size() >= 2) {
        m_draft.closed = close && m_draft.points.size() >= 3;
        pushUndo();
        ensureMyLayer().file.objects.push_back(m_draft);
        changed();
    } else {
        m_stateChanged.notify();
        m_repaintRequested.notify();
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// The selected object: handles, style

// ---------------------------------------------------------------------------------------------------------------------
// Edit points (as a presentation program): a shape becomes a line through points that can each be dragged, added
// (double tap on the line) and removed (double tap on the point)

bool AnalysisService::convertToPoints(AnalysisObject& obj) const
{
    using S = AnalysisObject::Shape;
    const std::vector<QPointF> cp = canvasPoints(obj);
    const std::optional<QPointF> origin = originOf(obj);
    if (cp.size() < 2 || !origin) {
        return false;
    }
    const QRectF box = QRectF(cp.front(), cp.back()).normalized();
    std::vector<QPointF> outline;
    bool closed = true;
    bool sharp = true;
    switch (obj.shape) {
    case S::Rectangle:
        outline = { box.topLeft(), box.topRight(), box.bottomRight(), box.bottomLeft() };
        break;
    case S::Triangle:
        outline = { QPointF(box.center().x(), box.top()), box.bottomRight(), box.bottomLeft() };
        break;
    case S::Diamond:
        outline = { QPointF(box.center().x(), box.top()), QPointF(box.right(), box.center().y()),
                    QPointF(box.center().x(), box.bottom()), QPointF(box.left(), box.center().y()) };
        break;
    case S::Pentagon: outline = polygonIn(box, 5, false);
        break;
    case S::Hexagon: outline = polygonIn(box, 6, false);
        break;
    case S::Star: outline = polygonIn(box, 5, true);
        break;
    case S::Callout: outline = calloutIn(box);
        break;
    case S::Circle: {
        // 12 points on the ellipse, smooth
        sharp = false;
        for (int k = 0; k < 12; ++k) {
            const double a = k * M_PI / 6.0;
            outline.push_back(QPointF(box.center().x() + box.width() / 2 * std::cos(a),
                                      box.center().y() + box.height() / 2 * std::sin(a)));
        }
        break;
    }
    case S::Line:
        closed = false;
        outline = { cp.front(), cp.back() };
        break;
    case S::Curve: {
        closed = false;
        sharp = false;
        QPointF c1, c2;
        curveControls(cp.front(), cp.back(), c1, c2);
        outline = { cp.front(), (cp.front() + c1 * 3 + c2 * 3 + cp.back()) / 8, cp.back() };
        break;
    }
    default:
        return false;
    }
    if (outline.size() < 2) {
        return false;
    }

    // The rotation goes into the points: they are where they are seen
    const QPointF centre = canvasBounds(obj).center();
    const double sp = spatium();
    obj.points.clear();
    for (const QPointF& p : outline) {
        obj.points.push_back((rotatedAround(p, centre, obj.rotation) - *origin) / sp);
    }
    obj.rotation = 0.0;
    obj.shape = S::Spline;
    obj.closed = closed;
    obj.sharp = sharp;
    return true;
}

int AnalysisService::pointMode() const
{
    return m_pointMode;
}

void AnalysisService::setPointMode(int mode)
{
    const AnalysisObject* sel = selectedObject();
    m_pointMode = (sel && sel->shape == AnalysisObject::Shape::Spline) ? std::clamp(mode, 0, 2) : 0;
    if (m_pointMode != 0) {
        m_tool = Tool::Select;
    }
    m_stateChanged.notify();
    m_repaintRequested.notify();
}

//! Add mode: a tap puts a point there (between the nearest two, or before the first / after the last of an open
//! curve) and it can be dragged at once. Remove mode: a tap on a point removes it.
bool AnalysisService::pointModeTap(const QPointF& pos)
{
    const AnalysisObject* sel = selectedObject();
    if (!sel || sel->shape != AnalysisObject::Shape::Spline) {
        m_pointMode = 0;
        m_stateChanged.notify();
        return false;
    }
    const std::vector<QPointF> pts = canvasPoints(*sel);
    const std::optional<QPointF> origin = originOf(*sel);
    if (pts.empty() || !origin) {
        return false;
    }
    const double sp = spatium();
    const QPointF centre = canvasBounds(*sel).center();
    const QPointF p = rotatedAround(pos, centre, -sel->rotation);
    const double radius = std::max(HANDLE_SP * 1.6, 1.0) * sp;
    const QString id = sel->id;

    if (m_pointMode == 2) {
        for (size_t k = 0; k < pts.size(); ++k) {
            if (QLineF(pts[k], p).length() <= radius) {
                if (pts.size() <= (sel->closed ? 3u : 2u)) {
                    return true; // fewer points is not a curve
                }
                pushUndo();
                if (AnalysisObject* o = selectedObject(); o && o->id == id) {
                    o->points.erase(o->points.begin() + long(k));
                }
                changed();
                return true;
            }
        }
        return hitTest(PointF::fromQPointF(pos)) == id; // on the curve but not on a point: nothing
    }

    // Add
    size_t insertAt = pts.size();
    if (pts.size() >= 2) {
        const size_t segments = sel->closed ? pts.size() : pts.size() - 1;
        double best = std::numeric_limits<double>::max();
        for (size_t k = 0; k < segments; ++k) {
            const double d = distanceToSegment(p, pts[k], pts[(k + 1) % pts.size()]);
            if (d < best) {
                best = d;
                insertAt = k + 1;
            }
        }
        if (!sel->closed) {
            // Beyond an end: the curve goes on from that end
            const double toFirst = QLineF(p, pts.front()).length();
            const double toLast = QLineF(p, pts.back()).length();
            if (insertAt == 1 && toFirst <= best + 1e-6 && toFirst < toLast) {
                insertAt = 0;
            } else if (insertAt == pts.size() - 1 && toLast <= best + 1e-6) {
                insertAt = pts.size();
            }
        }
    }
    const QPointF placed = sel->rotation == 0.0 ? snapped(p) : p;
    pushUndo();
    AnalysisObject* o = selectedObject();
    if (!o || o->id != id) {
        return true;
    }
    o->points.insert(o->points.begin() + long(insertAt), (placed - *origin) / sp);
    changed();

    // Drag it at once
    m_handle = Handle::Point;
    m_editPoint = int(insertAt);
    m_gestureOriginal = *o;
    m_gestureBounds = canvasBounds(*o);
    m_gesturePress = pos;
    return true;
}

bool AnalysisService::editPointsGesture(const QPointF& pos)
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const double sp = spatium();
    const bool isDouble = now - m_lastTapTime < 450 && QLineF(pos, m_lastTapPos).length() < 1.2 * sp;
    m_lastTapTime = now;
    m_lastTapPos = pos;

    const AnalysisObject* sel = selectedObject();
    if (!isDouble || !sel || sel->shape != AnalysisObject::Shape::Spline) {
        return false;
    }
    m_lastTapTime = 0;

    const std::vector<QPointF> pts = canvasPoints(*sel);
    const std::optional<QPointF> origin = originOf(*sel);
    if (pts.size() < 2 || !origin) {
        return false;
    }
    const QPointF centre = canvasBounds(*sel).center();
    const QPointF p = rotatedAround(pos, centre, -sel->rotation); // in the curve's own frame
    const double radius = std::max(HANDLE_SP * 1.6, 1.0) * sp;

    // On a point: it goes (a curve keeps 2 points, a closed one 3)
    for (size_t k = 0; k < pts.size(); ++k) {
        if (QLineF(pts[k], p).length() <= radius) {
            if (pts.size() <= (sel->closed ? 3u : 2u)) {
                return true;
            }
            const QString id = sel->id;
            pushUndo();
            if (AnalysisObject* o = selectedObject(); o && o->id == id) {
                o->points.erase(o->points.begin() + long(k));
            }
            changed();
            return true;
        }
    }

    // On the line: a new point there
    const size_t segments = sel->closed ? pts.size() : pts.size() - 1;
    double best = std::numeric_limits<double>::max();
    size_t insertAt = 0;
    QPointF where;
    for (size_t k = 0; k < segments; ++k) {
        QPointF foot;
        const double d = distanceToSegment(p, pts[k], pts[(k + 1) % pts.size()], &foot);
        if (d < best) {
            best = d;
            insertAt = k + 1;
            where = foot;
        }
    }
    if (best > 2.0 * radius) {
        return false;
    }
    const QPointF placed = sel->rotation == 0.0 ? snapped(p) : p;
    Q_UNUSED(where)
    pushUndo();
    if (AnalysisObject* o = selectedObject()) {
        o->points.insert(o->points.begin() + long(insertAt), (placed - *origin) / sp);
    }
    changed();
    return true;
}

AnalysisObject* AnalysisService::selectedObject()
{
    Layer* mine = myLayer();
    if (!mine || m_selectedId.isEmpty()) {
        return nullptr;
    }
    for (AnalysisObject& o : mine->file.objects) {
        if (o.id == m_selectedId) {
            return &o;
        }
    }
    return nullptr;
}

const AnalysisObject* AnalysisService::selectedObject() const
{
    return const_cast<AnalysisService*>(this)->selectedObject();
}

std::vector<std::pair<AnalysisService::Handle, QPointF> > AnalysisService::handlePositions(const AnalysisObject& obj) const
{
    const double sp = spatium();
    const QRectF b = canvasBounds(obj).adjusted(-0.3 * sp, -0.3 * sp, 0.3 * sp, 0.3 * sp);
    const QPointF c = b.center();
    std::vector<std::pair<Handle, QPointF> > handles = {
        { Handle::NW, b.topLeft() }, { Handle::N, QPointF(c.x(), b.top()) }, { Handle::NE, b.topRight() },
        { Handle::E, QPointF(b.right(), c.y()) }, { Handle::SE, b.bottomRight() },
        { Handle::S, QPointF(c.x(), b.bottom()) }, { Handle::SW, b.bottomLeft() }, { Handle::W, QPointF(b.left(), c.y()) },
        { Handle::Rotate, QPointF(c.x(), b.top() - ROTATE_HANDLE_SP * sp) },
    };
    for (auto& h : handles) {
        h.second = rotatedAround(h.second, canvasBounds(obj).center(), obj.rotation);
    }
    return handles;
}

AnalysisService::Handle AnalysisService::handleAt(const QPointF& pos) const
{
    const AnalysisObject* sel = selectedObject();
    if (!sel) {
        return Handle::None;
    }
    // Touch needs a bigger target than the drawn square
    const double radius = std::max(HANDLE_SP * 1.6, 1.0) * spatium();
    for (const auto& h : handlePositions(*sel)) {
        if (QLineF(h.second, pos).length() <= radius) {
            return h.first;
        }
    }
    return Handle::None;
}

void AnalysisService::applyHandleDrag(const QPointF& pos)
{
    AnalysisObject* obj = selectedObject();
    if (!obj) {
        return;
    }
    const double sp = spatium();
    const QRectF ob = m_gestureBounds;
    const QPointF center = ob.center();

    if (m_handle == Handle::Point) {
        const std::optional<QPointF> origin = originOf(m_gestureOriginal);
        if (!origin || m_editPoint < 0 || size_t(m_editPoint) >= obj->points.size()) {
            return;
        }
        QPointF p = rotatedAround(pos, center, -m_gestureOriginal.rotation);
        if (m_gestureOriginal.rotation == 0.0) {
            p = snapped(p);
        }
        obj->points[size_t(m_editPoint)] = (p - *origin) / sp;
        return;
    }

    if (m_handle == Handle::Rotate) {
        const QPointF a = m_gesturePress - center;
        const QPointF b = pos - center;
        double angle = m_gestureOriginal.rotation
                       + qRadiansToDegrees(std::atan2(b.y(), b.x()) - std::atan2(a.y(), a.x()));
        angle = std::fmod(angle + 360.0, 360.0);
        // Straight angles attract (all multiples of 15 degrees with the grid's snapping)
        const double step = m_snapToGrid ? 15.0 : 45.0;
        const double nearest = std::round(angle / step) * step;
        if (m_snapToGrid || std::abs(angle - nearest) < 4.0) {
            angle = nearest;
        }
        if (angle >= 360.0) {
            angle -= 360.0;
        }
        obj->rotation = angle;
        return;
    }

    // Resize, in the object's own frame (unrotated)
    QPointF p = rotatedAround(pos, center, -m_gestureOriginal.rotation);
    if (m_gestureOriginal.rotation == 0.0) {
        p = snapped(p);
    }
    QRectF nb = ob;
    switch (m_handle) {
    case Handle::NW: nb.setTopLeft(p); break;
    case Handle::N: nb.setTop(p.y()); break;
    case Handle::NE: nb.setTopRight(p); break;
    case Handle::E: nb.setRight(p.x()); break;
    case Handle::SE: nb.setBottomRight(p); break;
    case Handle::S: nb.setBottom(p.y()); break;
    case Handle::SW: nb.setBottomLeft(p); break;
    case Handle::W: nb.setLeft(p.x()); break;
    default: return;
    }
    const double minSize = 0.3 * sp;
    if (nb.width() < minSize) {
        (m_handle == Handle::W || m_handle == Handle::NW || m_handle == Handle::SW) ? nb.setLeft(nb.right() - minSize)
        : nb.setRight(nb.left() + minSize);
    }
    if (nb.height() < minSize) {
        (m_handle == Handle::N || m_handle == Handle::NW || m_handle == Handle::NE) ? nb.setTop(nb.bottom() - minSize)
        : nb.setBottom(nb.top() + minSize);
    }

    const std::optional<QPointF> origin = originOf(m_gestureOriginal);
    if (!origin) {
        return;
    }
    const bool isText = m_gestureOriginal.shape == AnalysisObject::Shape::Text
                        || m_gestureOriginal.shape == AnalysisObject::Shape::Symbol;
    const double sx = ob.width() > 0 ? nb.width() / ob.width() : 1.0;
    const double sy = ob.height() > 0 ? nb.height() / ob.height() : 1.0;
    if (isText) {
        // Text grows and shrinks with the height (and keeps its proportions)
        const double f = (m_handle == Handle::E || m_handle == Handle::W) ? sx : sy;
        obj->textSize = std::clamp(m_gestureOriginal.textSize * f, 0.5, 20.0);
        const QPointF topLeft(nb.left(), nb.top());
        obj->points = { (topLeft - *origin) / sp };
        return;
    }
    obj->points.clear();
    for (const QPointF& rel : m_gestureOriginal.points) {
        const QPointF c = *origin + rel * sp;
        const QPointF mapped(nb.left() + (c.x() - ob.left()) * sx, nb.top() + (c.y() - ob.top()) * sy);
        obj->points.push_back((mapped - *origin) / sp);
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// The grid. On the music (default): staff lines and spaces (finer steps for grids under half a space), note heads
// (left edge, centre, right edge) and barlines attract; between notes, the grid's step from the system's left edge.
// Off the music, or with the music grid off: a square grid from each page's top left corner.

AnalysisService::MusicGrid AnalysisService::musicGridOf(const engraving::System* system) const
{
    MusicGrid g;
    const engraving::Score* s = score();
    if (!s || !system) {
        return g;
    }
    g.area = system->canvasBoundingRect().toQRectF();
    const engraving::Measure* firstMeasure = system->firstMeasure();
    const engraving::Fraction tick = firstMeasure ? firstMeasure->tick() : engraving::Fraction(0, 1);

    for (engraving::staff_idx_t i = 0; i < s->nstaves(); ++i) {
        const engraving::SysStaff* ss = system->staff(i);
        const engraving::Staff* st = s->staff(i);
        if (!ss || !ss->show() || !st) {
            continue;
        }
        MusicGrid::Staff staff;
        staff.top = system->canvasPos().y() + ss->y();
        staff.half = st->lineDistance(tick) * st->spatium(tick) / 2.0;
        staff.lines = std::max(1, st->lines(tick));
        if (staff.half > 0) {
            g.staves.push_back(staff);
        }
    }

    for (const engraving::MeasureBase* mb : system->measures()) {
        if (!mb->isMeasure()) {
            continue;
        }
        const engraving::Measure* m = engraving::toMeasure(mb);
        const double mx = m->canvasPos().x();
        g.xs.push_back(mx);
        g.xs.push_back(mx + m->width());
        for (engraving::Segment* seg = m->first(engraving::SegmentType::ChordRest); seg;
             seg = seg->next(engraving::SegmentType::ChordRest)) {
            for (engraving::track_idx_t t = 0; t < s->ntracks(); ++t) {
                const engraving::EngravingItem* e = seg->element(t);
                if (!e || !e->visible()) {
                    continue;
                }
                if (e->isChord()) {
                    for (const engraving::Note* n : engraving::toChord(e)->notes()) {
                        const double x0 = n->canvasPos().x();
                        const double w = n->headWidth();
                        g.xs.push_back(x0);
                        g.xs.push_back(x0 + w / 2);
                        g.xs.push_back(x0 + w);
                    }
                } else {
                    const RectF r = e->canvasBoundingRect();
                    g.xs.push_back(r.left());
                    g.xs.push_back(r.center().x());
                    g.xs.push_back(r.right());
                }
            }
        }
    }
    std::sort(g.xs.begin(), g.xs.end());
    g.xs.erase(std::unique(g.xs.begin(), g.xs.end(), [](double a, double b) { return std::abs(a - b) < 0.01; }), g.xs.end());
    g.valid = !g.staves.empty();
    return g;
}

AnalysisService::MusicGrid AnalysisService::musicGridNear(const QPointF& canvasPos) const
{
    const engraving::Score* s = score();
    if (!s || !m_gridMusic) {
        return MusicGrid();
    }
    const engraving::System* best = nullptr;
    double bestDistance = std::numeric_limits<double>::max();
    for (const engraving::Page* page : s->pages()) {
        for (const engraving::System* system : page->systems()) {
            if (system->staves().empty()) {
                continue;
            }
            const QRectF r = system->canvasBoundingRect().toQRectF();
            const double dx = std::max({ r.left() - canvasPos.x(), 0.0, canvasPos.x() - r.right() });
            const double dy = std::max({ r.top() - canvasPos.y(), 0.0, canvasPos.y() - r.bottom() });
            const double d = dx * dx + dy * dy;
            if (d < bestDistance) {
                bestDistance = d;
                best = system;
            }
        }
    }
    // Far from any system (title, margins): the page grid
    const double reach = 6.0 * spatium();
    if (!best || bestDistance > reach * reach) {
        return MusicGrid();
    }
    return musicGridOf(best);
}

QPointF AnalysisService::pageSnapped(const QPointF& canvasPos) const
{
    const engraving::Score* s = score();
    if (!s || s->pages().empty()) {
        return canvasPos;
    }
    const engraving::Page* page = s->pages().front();
    double best = std::numeric_limits<double>::max();
    for (const engraving::Page* pg : s->pages()) {
        const QRectF r(toQ(pg->pos()), pg->ldata()->bbox().size().toQSizeF());
        const double d = r.contains(canvasPos) ? 0.0 : QLineF(r.center(), canvasPos).length();
        if (d < best) {
            best = d;
            page = pg;
        }
    }
    const double step = m_gridSize * spatium();
    if (step <= 0) {
        return canvasPos;
    }
    const QPointF o = toQ(page->pos());
    return QPointF(o.x() + std::round((canvasPos.x() - o.x()) / step) * step,
                   o.y() + std::round((canvasPos.y() - o.y()) / step) * step);
}

double AnalysisService::snapX(double x, const QPointF& near) const
{
    const MusicGrid g = musicGridNear(near);
    if (!g.valid) {
        return pageSnapped(QPointF(x, near.y())).x();
    }
    const double sp = spatium();
    if (!g.xs.empty()) {
        const double n = nearestOf(g.xs, x);
        if (std::abs(n - x) <= std::max(0.5, std::min(m_gridSize, 1.0)) * sp) {
            return n; // a note head or a barline
        }
    }
    const double step = m_gridSize * sp;
    return g.area.left() + std::round((x - g.area.left()) / step) * step;
}

double AnalysisService::snapY(double y, const QPointF& near) const
{
    const MusicGrid g = musicGridNear(near);
    if (!g.valid) {
        return pageSnapped(QPointF(near.x(), y)).y();
    }
    // The nearest staff; its lines and spaces, and the same steps above and below (ledger lines)
    const MusicGrid::Staff* staff = &g.staves.front();
    double best = std::numeric_limits<double>::max();
    for (const MusicGrid::Staff& st : g.staves) {
        const double centre = st.top + st.half * (st.lines - 1);
        if (std::abs(centre - y) < best) {
            best = std::abs(centre - y);
            staff = &st;
        }
    }
    double step = staff->half;
    if (m_gridSize < 0.5) {
        step = staff->half * (m_gridSize / 0.5); // finer: quarter spaces, tenths...
    }
    return staff->top + std::round((y - staff->top) / step) * step;
}

QPointF AnalysisService::snapped(const QPointF& canvasPos) const
{
    if (!m_snapToGrid) {
        return canvasPos;
    }
    return QPointF(snapX(canvasPos.x(), canvasPos), snapY(canvasPos.y(), canvasPos));
}

void AnalysisService::paintGrid(draw::Painter* painter) const
{
    const engraving::Score* s = score();
    const double sp = spatium();
    const double step = m_gridSize * sp;
    if (!s || step <= 0) {
        return;
    }
    // Lines closer than a few pixels on the screen: every other one, and so on (snapping keeps the fine step)
    double scale = std::abs(painter->worldTransform().m11());
    if (scale <= 0) {
        scale = 1.0;
    }
    auto visibleStep = [scale](double st) {
        while (st * scale < 5.0) {
            st *= 2.0;
        }
        return st;
    };

    painter->save();
    painter->setBrush(draw::BrushStyle::NoBrush);
    const double lineWidth = std::max(0.5, 0.04 * sp);
    const draw::Pen fine(Color(60, 130, 230, 45), lineWidth);
    const draw::Pen music(Color(230, 120, 30, 95), lineWidth);

    for (const engraving::Page* page : s->pages()) {
        const QRectF pageRect(toQ(page->pos()), page->ldata()->bbox().size().toQSizeF());
        if (!m_gridMusic) {
            const double v = visibleStep(step);
            std::vector<LineF> lines;
            for (double x = pageRect.left(); x <= pageRect.right(); x += v) {
                lines.emplace_back(PointF(x, pageRect.top()), PointF(x, pageRect.bottom()));
            }
            for (double y = pageRect.top(); y <= pageRect.bottom(); y += v) {
                lines.emplace_back(PointF(pageRect.left(), y), PointF(pageRect.right(), y));
            }
            painter->setPen(fine);
            painter->drawLines(lines);
            continue;
        }

        for (const engraving::System* system : page->systems()) {
            const MusicGrid g = musicGridOf(system);
            if (!g.valid) {
                continue;
            }
            const QRectF area = g.area.adjusted(0, -4 * sp, 0, 4 * sp);
            std::vector<LineF> fineLines;
            std::vector<LineF> musicLines;

            // Between the notes: the grid's step
            const double vx = visibleStep(step);
            for (double x = area.left(); x <= area.right(); x += vx) {
                fineLines.emplace_back(PointF(x, area.top()), PointF(x, area.bottom()));
            }
            // Note heads and barlines
            for (double x : g.xs) {
                if (x >= area.left() - 0.01 && x <= area.right() + 0.01) {
                    musicLines.emplace_back(PointF(x, area.top()), PointF(x, area.bottom()));
                }
            }
            // Each staff's lines and spaces, and finer steps
            for (const MusicGrid::Staff& st : g.staves) {
                const double from = st.top - 4 * sp;
                const double to = st.top + st.half * 2 * (st.lines - 1) + 4 * sp;
                const double fineStep = m_gridSize < 0.5 ? st.half * (m_gridSize / 0.5) : st.half;
                const double vy = visibleStep(fineStep);
                const int first = int(std::ceil((from - st.top) / vy));
                for (int k = first; st.top + k * vy <= to; ++k) {
                    const double y = st.top + k * vy;
                    const double inHalves = (y - st.top) / st.half;
                    const bool onPosition = std::abs(inHalves - std::round(inHalves)) < 0.01;
                    (onPosition ? musicLines : fineLines).emplace_back(PointF(area.left(), y), PointF(area.right(), y));
                }
            }
            painter->setPen(fine);
            painter->drawLines(fineLines);
            painter->setPen(music);
            painter->drawLines(musicLines);
        }
    }
    painter->restore();
}

void AnalysisService::paintCurvePoints(draw::Painter* painter, const AnalysisObject& obj) const
{
    const double sp = spatium();
    const std::vector<QPointF> pts = canvasPoints(obj);
    const QPointF center = canvasBounds(obj).center();
    const double h = HANDLE_SP * sp * 0.8;
    painter->save();
    painter->setPen(draw::Pen(Color(30, 120, 255), std::max(0.5, 0.06 * sp)));
    for (size_t k = 0; k < pts.size(); ++k) {
        const QPointF p = rotatedAround(pts[k], center, obj.rotation);
        painter->setBrush(draw::Brush(k == 0 ? Color(30, 120, 255) : Color::WHITE));
        painter->drawEllipse(RectF(p.x() - h / 2, p.y() - h / 2, h, h));
    }
    painter->restore();
}

void AnalysisService::paintSelection(draw::Painter* painter, const AnalysisObject& obj) const
{
    const double sp = spatium();
    if (obj.shape == AnalysisObject::Shape::Spline) {
        paintCurvePoints(painter, obj);
    }
    const QRectF b = canvasBounds(obj).adjusted(-0.3 * sp, -0.3 * sp, 0.3 * sp, 0.3 * sp);
    const QPointF c = canvasBounds(obj).center();
    painter->save();
    painter->translate(c.x(), c.y());
    painter->rotate(obj.rotation);
    painter->translate(-c.x(), -c.y());

    const Color blue(30, 120, 255);
    painter->setPen(draw::Pen(blue, std::max(0.5, 0.07 * sp), draw::PenStyle::DashLine));
    painter->setBrush(draw::BrushStyle::NoBrush);
    painter->drawRect(RectF::fromQRectF(b));
    // The rotation handle, on a stem above the top edge
    const PointF top(b.center().x(), b.top());
    const PointF knob(b.center().x(), b.top() - ROTATE_HANDLE_SP * sp);
    painter->drawLine(top, knob);
    painter->restore();

    painter->save();
    painter->setPen(draw::Pen(blue, std::max(0.5, 0.06 * sp)));
    painter->setBrush(draw::Brush(Color::WHITE));
    const double h = HANDLE_SP * sp;
    for (const auto& handle : handlePositions(obj)) {
        const RectF r(handle.second.x() - h / 2, handle.second.y() - h / 2, h, h);
        if (handle.first == Handle::Rotate) {
            painter->setBrush(draw::Brush(blue));
            painter->drawEllipse(r);
            painter->setBrush(draw::Brush(Color::WHITE));
        } else {
            painter->drawRect(r);
        }
    }
    painter->restore();
}

bool AnalysisService::gridVisible() const { return m_gridVisible; }

void AnalysisService::setGridVisible(bool visible)
{
    m_gridVisible = visible;
    QSettings().setValue(QStringLiteral("analysis/gridVisible"), visible);
    m_stateChanged.notify();
    m_repaintRequested.notify();
}

bool AnalysisService::gridMusic() const { return m_gridMusic; }

void AnalysisService::setGridMusic(bool music)
{
    m_gridMusic = music;
    QSettings().setValue(QStringLiteral("analysis/gridMusic"), music);
    m_stateChanged.notify();
    m_repaintRequested.notify();
}

bool AnalysisService::snapToGrid() const { return m_snapToGrid; }

void AnalysisService::setSnapToGrid(bool snap)
{
    m_snapToGrid = snap;
    QSettings().setValue(QStringLiteral("analysis/snapToGrid"), snap);
    m_stateChanged.notify();
}

double AnalysisService::gridSize() const { return m_gridSize; }

void AnalysisService::setGridSize(double spatiums)
{
    m_gridSize = std::clamp(spatiums, 0.1, 8.0);
    QSettings().setValue(QStringLiteral("analysis/gridSize"), m_gridSize);
    m_stateChanged.notify();
    m_repaintRequested.notify();
}

static QString colorText(const QColor& c)
{
    return c.isValid() ? c.name(QColor::HexArgb) : QString();
}

QVariantMap AnalysisService::selectionProperties() const
{
    const AnalysisObject* o = selectedObject();
    if (!o) {
        return {};
    }
    const bool isText = o->shape == AnalysisObject::Shape::Text || o->shape == AnalysisObject::Shape::Symbol;
    return {
        { "shape", int(o->shape) },
        { "closed", o->canFill() },
        { "isSpline", o->shape == AnalysisObject::Shape::Spline },
        { "splineClosed", o->closed },
        { "sharp", o->sharp },
        { "canEditPoints", [this, o]() {
              AnalysisObject copy = *o;
              return o->shape != AnalysisObject::Shape::Spline && convertToPoints(copy);
          }() },
        { "isText", isText },
        { "isPlainText", o->shape == AnalysisObject::Shape::Text },
        { "color", colorText(o->color) },
        { "fill", colorText(o->fill) },
        { "opacity", o->opacity },
        { "width", o->width },
        { "dash", o->dash == AnalysisObject::Dash::Dashed ? "dashed" : o->dash == AnalysisObject::Dash::Dotted ? "dotted" : "solid" },
        { "rotation", o->rotation },
        { "text", o->text },
        { "textSize", o->textSize },
        { "bold", o->bold },
        { "italic", o->italic },
        { "underline", o->underline },
        { "font", o->fontFamily },
        { "align", o->align == AnalysisObject::Align::Center ? "center" : o->align == AnalysisObject::Align::Right ? "right" : "left" },
    };
}

void AnalysisService::setSelectionProperty(const QString& key, const QVariant& value)
{
    AnalysisObject* o = selectedObject();
    if (!o) {
        return;
    }
    // Dragging a slider: one undo step for the whole drag
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (key != m_lastPropKey || now - m_lastPropTime > 1500) {
        pushUndo();
        o = selectedObject();
        if (!o) {
            return;
        }
    }
    m_lastPropKey = key;
    m_lastPropTime = now;

    if (key == "color") {
        o->color = QColor(value.toString());
    } else if (key == "fill") {
        o->fill = value.toString().isEmpty() ? QColor() : QColor(value.toString());
    } else if (key == "opacity") {
        o->opacity = std::clamp(value.toDouble(), 0.05, 1.0);
    } else if (key == "width") {
        o->width = std::clamp(value.toDouble(), 0.05, 2.0);
    } else if (key == "dash") {
        const QString d = value.toString();
        o->dash = d == "dashed" ? AnalysisObject::Dash::Dashed : d == "dotted" ? AnalysisObject::Dash::Dotted
                  : AnalysisObject::Dash::Solid;
    } else if (key == "rotation") {
        o->rotation = std::fmod(std::fmod(value.toDouble(), 360.0) + 360.0, 360.0);
    } else if (key == "text") {
        const QString t = value.toString();
        if (!t.trimmed().isEmpty()) {
            o->text = t;
        }
    } else if (key == "textSize") {
        o->textSize = std::clamp(value.toDouble(), 0.5, 20.0);
    } else if (key == "bold") {
        o->bold = value.toBool();
    } else if (key == "italic") {
        o->italic = value.toBool();
    } else if (key == "underline") {
        o->underline = value.toBool();
    } else if (key == "font") {
        o->fontFamily = value.toString();
    } else if (key == "editPoints") {
        if (!convertToPoints(*o)) {
            return;
        }
    } else if (key == "sharp") {
        if (o->shape != AnalysisObject::Shape::Spline) {
            return;
        }
        o->sharp = value.toBool();
    } else if (key == "splineClosed") {
        if (o->shape != AnalysisObject::Shape::Spline || (value.toBool() && o->points.size() < 3)) {
            return;
        }
        o->closed = value.toBool();
    } else if (key == "align") {
        const QString a = value.toString();
        o->align = a == "center" ? AnalysisObject::Align::Center : a == "right" ? AnalysisObject::Align::Right
                   : AnalysisObject::Align::Left;
    } else {
        return;
    }
    changed();
}

void AnalysisService::arrangeSelection(bool toFront)
{
    Layer* mine = myLayer();
    if (!mine || m_selectedId.isEmpty()) {
        return;
    }
    auto& objs = mine->file.objects;
    auto it = std::find_if(objs.begin(), objs.end(), [this](const AnalysisObject& o) { return o.id == m_selectedId; });
    if (it == objs.end()) {
        return;
    }
    pushUndo();
    AnalysisObject obj = *it;
    objs.erase(std::find_if(objs.begin(), objs.end(), [this](const AnalysisObject& o) { return o.id == m_selectedId; }));
    if (toFront) {
        objs.push_back(obj);
    } else {
        objs.insert(objs.begin(), obj);
    }
    changed();
}

int AnalysisService::paintLayers(draw::Painter* painter, const QRectF& clip, bool withSelection) const
{
    int count = 0;
    painter->save();
    painter->setAntialiasing(true);
    // Others below, mine on top
    for (auto it = m_layers.rbegin(); it != m_layers.rend(); ++it) {
        if (!it->visible) {
            continue;
        }
        for (const AnalysisObject& obj : it->file.objects) {
            // A straight line has an empty bounding box: a margin, so that it still meets the clip
            if (clip.isValid() && !canvasBounds(obj).adjusted(-1, -1, 1, 1).intersects(clip)) {
                continue;
            }
            paintObject(painter, obj, withSelection && it->mine && obj.id == m_selectedId);
            ++count;
        }
    }
    painter->restore();
    return count;
}

void AnalysisService::paint(draw::Painter* painter)
{
    if (!isActive()) {
        return;
    }
    if (m_gridVisible) {
        paintGrid(painter);
    }
    paintLayers(painter);
    if (const AnalysisObject* sel = selectedObject()) {
        paintSelection(painter, *sel);
    }
    if (m_drawing) {
        painter->save();
        painter->setAntialiasing(true);
        paintObject(painter, m_draft, false);
        if (m_curving) {
            paintCurvePoints(painter, m_draft);
        }
        painter->restore();
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// PDF

Ret AnalysisService::exportPdf()
{
    notation::INotationPtr notation = globalContext()->currentNotation();
    if (!notation || !isAvailable()) {
        LOGE() << "Analysis PDF: no score";
        return make_ret(Ret::Code::UnknownError, muse::trc("analysis", "Open a saved score first."));
    }

    const QFileInfo score(m_scorePath);
    //: The name of the exported PDF: %1 is the name of the score
    const QString fileName = muse::qtrc("analysis", "%1 (analysis).pdf").arg(score.completeBaseName());

#ifdef Q_OS_ANDROID
    const QString dir = globalConfiguration()->userAppDataPath().toQString() + "/exports";
    QDir().mkpath(dir);
    const QString path = dir + "/" + fileName;
#else
    QString path = interactive()->selectSavingFileSync(muse::trc("analysis", "Export with analysis"),
                                                       io::path_t(score.absolutePath() + "/" + fileName),
                                                       { muse::trc("analysis", "PDF file") + " (*.pdf)" }).toQString();
    if (path.isEmpty()) {
        return make_ret(Ret::Code::Cancel);
    }
    if (!path.endsWith(QStringLiteral(".pdf"), Qt::CaseInsensitive)) {
        path += QStringLiteral(".pdf");
    }
#endif
    LOGI() << "Analysis PDF: writing " << path.toStdString();

    // Into memory first (as MuseScore's own PDF export), then the file
    QByteArray data;
    {
        QBuffer buffer(&data);
        buffer.open(QIODevice::WriteOnly);

        const SizeF pageSize = notation->painting()->pageSizeInch();
        QPdfWriter pdf(&buffer);
        pdf.setResolution(300);
        pdf.setCreator(QStringLiteral("VibeScore"));
        pdf.setTitle(score.completeBaseName());
        pdf.setPageMargins(QMarginsF());
        pdf.setPageLayout(QPageLayout(QPageSize(QSizeF(pageSize.width(), pageSize.height()), QPageSize::Inch),
                                      QPageLayout::Orientation::Portrait, QMarginsF()));

        draw::Painter painter(&pdf, "analysispdf");
        if (!painter.isActive()) {
            LOGE() << "Analysis PDF: the painter could not start";
            return make_ret(Ret::Code::UnknownError, muse::trc("analysis", "The PDF could not be written."));
        }

        const auto& pages = notation->elements()->pages();
        for (size_t i = 0; i < pages.size(); ++i) {
            if (i > 0) {
                pdf.newPage();
            }
            notation::INotationPainting::Options opt;
            opt.deviceDpi = pdf.logicalDpiX();
            opt.fromPage = int(i);
            opt.toPage = int(i);
            opt.printPageBackground = true;
            notation->painting()->paintPdf(&painter, opt);

            // The analysis on the page, with its own transform (not whatever the score's painting left): the page
            // in engraving units (1200 DPI) on the PDF page, the canvas moved so that this page is at 0,0
            const engraving::Page* page = pages.at(i);
            const RectF pageBox = page->ldata()->bbox();
            const QRectF pageRect = QRectF(toQ(page->pos()), pageBox.size().toQSizeF());
            painter.save();
            painter.setClipping(false);
            painter.setWorldTransform(draw::Transform());
            painter.setViewport(RectF(0.0, 0.0, std::lrint(pageSize.width() * pdf.logicalDpiX()),
                                      std::lrint(pageSize.height() * pdf.logicalDpiY())));
            painter.setWindow(RectF(0.0, 0.0, std::lrint(pageSize.width() * engraving::DPI),
                                    std::lrint(pageSize.height() * engraving::DPI)));
            painter.translate(-page->pos().x(), -page->pos().y());
            const int drawn = paintLayers(&painter, pageRect, false);
            painter.restore();
            LOGI() << "Analysis PDF: page " << i + 1 << ", " << drawn << " objects";
        }
        painter.endDraw();
    }

    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size()) {
        LOGE() << "Analysis PDF: cannot write " << path.toStdString() << ": " << file.errorString().toStdString();
        return make_ret(Ret::Code::UnknownError, file.errorString().toStdString());
    }
    file.close();
    LOGI() << "Analysis PDF: written, " << data.size() << " bytes";

#ifdef Q_OS_ANDROID
    QJniEnvironment env;
    jobjectArray jpaths = env->NewObjectArray(1, env.findClass("java/lang/String"), nullptr);
    const QJniObject jpath = QJniObject::fromString(path);
    env->SetObjectArrayElement(jpaths, 0, jpath.object<jstring>());
    const QJniObject context = QNativeInterface::QAndroidApplication::context();
    const QJniObject title = QJniObject::fromString(muse::qtrc("analysis", "Share the score with analysis"));
    QJniObject::callStaticMethod<void>("io/github/m1omg/vibescore/VibeScoreShare", "shareFiles",
                                       "(Landroid/content/Context;[Ljava/lang/String;Ljava/lang/String;)V",
                                       context.object(), jpaths, title.object<jstring>());
    env.checkAndClearExceptions();
#else
    interactive()->info(muse::trc("analysis", "PDF exported"), IInteractive::Text(QDir::toNativeSeparators(path).toStdString()));
    interactive()->revealInFileBrowser(io::path_t(path));
#endif
    return make_ok();
}
