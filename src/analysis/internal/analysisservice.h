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
#pragma once

#include <optional>
#include <utility>
#include <vector>

#include <QFileSystemWatcher>
#include <QObject>
#include <QRectF>
#include <QVariantMap>
#include <QTimer>

#include "async/asyncable.h"
#include "modularity/ioc.h"
#include "context/iglobalcontext.h"
#include "global/iinteractive.h"
#include "global/iglobalconfiguration.h"
#include "drive/idriveservice.h"

#include "../ianalysisservice.h"
#include "analysisdocument.h"

namespace mu::engraving {
class Score;
class Measure;
class System;
}

namespace mu::analysis {
class AnalysisService : public QObject, public IAnalysisService, public muse::Contextable, public muse::async::Asyncable
{
    Q_OBJECT

    muse::ContextInject<context::IGlobalContext> globalContext = { this };
    muse::ContextInject<muse::IInteractive> interactive = { this };
    muse::GlobalInject<muse::IGlobalConfiguration> globalConfiguration;
    muse::ContextInject<drive::IDriveService> driveService = { this };

public:
    explicit AnalysisService(const muse::modularity::ContextPtr& iocCtx);

    void init();

    bool isAvailable() const override;
    bool isActive() const override;
    void setActive(bool active) override;
    muse::async::Notification stateChanged() const override;
    muse::async::Notification repaintRequested() const override;

    Tool tool() const override;
    void setTool(Tool tool) override;
    QColor color() const override;
    void setColor(const QColor& color) override;
    double lineWidth() const override;
    void setLineWidth(double spatiums) override;
    QString symbol() const override;
    void setSymbol(const QString& symbol) override;

    QList<LayerInfo> layers() const override;
    void setLayerVisible(const QString& layerId, bool visible) override;

    bool canUndo() const override;
    bool canRedo() const override;
    void undo() override;
    void redo() override;
    bool hasSelection() const override;
    void deleteSelection() override;
    bool gridVisible() const override;
    void setGridVisible(bool visible) override;
    bool snapToGrid() const override;
    void setSnapToGrid(bool snap) override;
    double gridSize() const override;
    void setGridSize(double spatiums) override;
    bool gridMusic() const override;
    int pointMode() const override;
    void setPointMode(int mode) override;
    void setGridMusic(bool music) override;

    QVariantMap selectionProperties() const override;
    void setSelectionProperty(const QString& key, const QVariant& value) override;
    void arrangeSelection(bool toFront) override;

    void copySelection() override;
    void cutSelection() override;
    bool canPaste() const override;
    void paste() override;
    void clearMyLayer() override;

    muse::async::Notification textRequested() const override;
    void addText(const QString& text) override;
    bool curveInProgress() const override;
    void finishCurve(bool close = false) override;

    bool pointerPress(const muse::PointF& pos) override;
    bool pointerMove(const muse::PointF& pos) override;
    bool pointerRelease(const muse::PointF& pos) override;
    bool keyPress(int key, Qt::KeyboardModifiers modifiers) override;

    void paint(muse::draw::Painter* painter) override;

    muse::Ret exportPdf() override;

private:
    enum class Handle {
        None, N, S, E, W, NE, NW, SE, SW, Rotate, Point
    };

    struct Layer {
        QString id;
        QString path;
        AnalysisLayerFile file;
        bool mine = false;
        bool visible = true;
    };

    engraving::Score* score() const;
    double spatium() const;

    // The score open, its layers
    void onProjectChanged();
    void loadLayers();
    void reloadChangedLayers();
    Layer* myLayer();
    const Layer* myLayer() const;
    Layer& ensureMyLayer();
    QString authorId() const;          // the layer of mine: the account's, or this device's
    QString accountAuthorId() const;   // "" while the Google account is not known
    QString deviceAuthorId() const;    // this device's (older layers)
    bool isMineId(const QString& id) const;
    void mergeOlderLayersOfMine();
    QString authorName() const;
    void scheduleSave();
    void saveMyLayer();

    // Anchors: an object is placed relative to a measure (its start) and a staff (its top line)
    bool anchorAt(const muse::PointF& canvasPos, AnalysisObject& obj, QPointF& origin) const;
    std::optional<QPointF> originOf(const AnalysisObject& obj) const;
    std::vector<QPointF> canvasPoints(const AnalysisObject& obj) const;
    QRectF canvasBounds(const AnalysisObject& obj) const;
    QString hitTest(const muse::PointF& pos) const; // an object of my layer

    // Editing
    void pushUndo();
    void changed();
    QString newId() const;
    AnalysisObject::Shape shapeForTool() const;

    void paintObject(muse::draw::Painter* painter, const AnalysisObject& obj, bool selected) const;
    void paintSelection(muse::draw::Painter* painter, const AnalysisObject& obj) const;
    void paintGrid(muse::draw::Painter* painter) const;

    //! The music around a point: the x of note heads (left, centre, right) and barlines, the staves' lines
    struct MusicGrid {
        bool valid = false;
        QRectF area;                         // the system
        std::vector<double> xs;              // note heads and barlines
        struct Staff { double top = 0; double half = 0; int lines = 5; };
        std::vector<Staff> staves;
    };
    MusicGrid musicGridNear(const QPointF& canvasPos) const;
    MusicGrid musicGridOf(const mu::engraving::System* system) const;
    double snapX(double x, const QPointF& near) const;
    double snapY(double y, const QPointF& near) const;
    QPointF pageSnapped(const QPointF& canvasPos) const;
    bool convertToPoints(AnalysisObject& obj) const;
    bool editPointsGesture(const QPointF& pos);
    bool pointModeTap(const QPointF& pos);
    void paintCurvePoints(muse::draw::Painter* painter, const AnalysisObject& obj) const;

    // The selected object
    AnalysisObject* selectedObject();
    const AnalysisObject* selectedObject() const;
    std::vector<std::pair<Handle, QPointF> > handlePositions(const AnalysisObject& obj) const;
    Handle handleAt(const QPointF& canvasPos) const;
    void applyHandleDrag(const QPointF& canvasPos);
    QPointF snapped(const QPointF& canvasPos) const; // to the grid, if snapping is on
    //! The visible layers; clip: canvas rect (invalid: all). Returns how many objects were drawn.
    int paintLayers(muse::draw::Painter* painter, const QRectF& clip = QRectF(), bool withSelection = true) const;

    bool m_active = false;
    Tool m_tool = Tool::Pen;
    QColor m_color = QColor(220, 30, 30);
    double m_width = 0.25;
    QString m_symbol = QStringLiteral("★");

    QString m_scorePath;
    std::vector<Layer> m_layers;
    std::vector<std::vector<AnalysisObject> > m_undo;
    std::vector<std::vector<AnalysisObject> > m_redo;

    // Pointer gestures
    bool m_drawing = false;
    AnalysisObject m_draft;
    QPointF m_draftOrigin;
    QString m_selectedId;
    std::optional<AnalysisObject> m_clipboard;   // the copied drawing
    std::optional<QPointF> m_pasteAt;           // canvas: the last tap on an empty spot (Select tool)
    int m_pasteCount = 0;                       // pasting again without a new spot: each copy a bit further
    bool m_moving = false;
    QPointF m_moveStart;
    std::vector<QPointF> m_moveOriginalPoints;
    QRectF m_moveOriginalBounds;
    Handle m_handle = Handle::None;          // resizing or rotating with it
    int m_editPoint = -1;                    // Handle::Point: which point of the curve
    bool m_curving = false;                  // the curve tool: a curve being drawn, point by point
    bool m_curveDragging = false;
    AnalysisObject m_gestureOriginal;
    QRectF m_gestureBounds;
    QPointF m_gesturePress;
    QString m_lastPropKey;                   // one undo step per slider drag
    qint64 m_lastPropTime = 0;

    bool m_gridVisible = false;
    bool m_snapToGrid = false;
    double m_gridSize = 1.0;                 // staff spaces
    bool m_gridMusic = true;                 // the grid follows staves and notes
    int m_pointMode = 0;                     // the selected curve: 1 add points, 2 remove points
    qint64 m_lastTapTime = 0;                // a second tap soon after, at the same place: a double tap
    QPointF m_lastTapPos;
    muse::PointF m_textPos;

    QFileSystemWatcher m_watcher;
    QTimer m_saveTimer;
    QTimer m_reloadTimer;
    bool m_saving = false;

    muse::async::Notification m_stateChanged;
    muse::async::Notification m_repaintRequested;
    muse::async::Notification m_textRequested;
};
}
