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

#include <QObject>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

#include "draw/painter.h"
#include "draw/types/geometry.h"

#include "engraving/dom/pageobject.h"
#include "notation/inotation.h"

namespace mu::engraving {
class Page;
class Score;
class System;
}

namespace mu::notation {
//! "Arrange" in the notation view: the page is like a slide, the staves (systems), the texts and the shapes are
//! objects on it. Drag an object to move it (also to another page), its handles to resize it, blank paper to draw a
//! new staff, or what is chosen in the toolbar.
class FreeBlocksTool : public QObject
{
    Q_OBJECT

    Q_PROPERTY(int insertType READ insertType WRITE setInsertType NOTIFY changed)

    Q_PROPERTY(bool hasBlock READ hasBlock NOTIFY changed)
    Q_PROPERTY(bool blockFreeTime READ blockFreeTime WRITE setBlockFreeTime NOTIFY changed)
    Q_PROPERTY(QVariantList blockParts READ blockParts NOTIFY changed) // { id, name, shown }

    Q_PROPERTY(bool hasObject READ hasObject NOTIFY changed)
    Q_PROPERTY(QVariantMap object READ object NOTIFY changed) // the style of the selected text or shape

    Q_PROPERTY(int pagesCount READ pagesCount NOTIFY changed)

public:
    struct Callbacks {
        std::function<INotationPtr()> notation;
        std::function<double()> scaling;
        std::function<void()> repaint;
        std::function<void()> activeChanged;
        std::function<void(const muse::RectF&)> showRect;
        std::function<void()> selectInstruments;
    };

    //! What a drag draws. The numbers are used in ArrangeToolbar.qml
    enum InsertType {
        Staff = 0, // on blank paper; elsewhere the drag moves things
        FreeStaff, // without measures
        Text,
        Rectangle,
        Ellipse,
        Line,
        Arrow,
        Freehand
    };

    explicit FreeBlocksTool(const Callbacks& callbacks);

    bool isActive() const;
    void setActive(bool active);

    void reset(); // another score
    void onNotationChanged();
    bool isBlankPage() const; // no staff on the page

    int insertType() const;
    void setInsertType(int type);

    bool hasBlock() const;
    bool blockFreeTime() const;
    void setBlockFreeTime(bool freeTime);
    QVariantList blockParts() const;
    Q_INVOKABLE void setBlockPartShown(const QString& id, bool shown);
    Q_INVOKABLE void selectInstruments();

    bool hasObject() const;
    QVariantMap object() const;
    Q_INVOKABLE void setObjectProperty(const QString& key, const QVariant& value);

    int pagesCount() const;
    Q_INVOKABLE void addPage();
    Q_INVOKABLE void removePage();

    Q_INVOKABLE void duplicateSelection();
    Q_INVOKABLE void removeSelection();

    void pointerPress(const muse::PointF& pos);
    void pointerMove(const muse::PointF& pos, Qt::KeyboardModifiers modifiers);
    void pointerRelease(const muse::PointF& pos);
    void doubleClick(const muse::PointF& pos);
    bool isPointerDown() const;

    bool acceptsKey(int key, Qt::KeyboardModifiers modifiers) const;
    bool keyPress(int key, Qt::KeyboardModifiers modifiers);

    void paint(muse::draw::Painter* painter) const;

signals:
    void changed();
    void textEditRequested();

private:
    enum class Action {
        None, Move, Resize, Create
    };

    mu::engraving::Score* score() const;
    double handleRadius() const;

    mu::engraving::System* selectedSystem() const;
    const mu::engraving::PageObject* selectedObject() const;
    mu::engraving::System* systemAt(const muse::PointF& pos) const;
    int objectAt(const muse::PointF& pos, bool behind) const; // index, -1: none
    mu::engraving::Page* pageAt(const muse::PointF& pos) const;
    mu::engraving::Page* currentPage() const;
    bool isBlock(const mu::engraving::System* system) const;

    // In canvas coordinates. The rectangle of a line goes from its start to its end
    muse::RectF blockRect(const mu::engraving::System* system) const;
    muse::RectF objectRect(const mu::engraving::PageObject& object) const;
    std::vector<muse::PointF> handles() const; // of the selected thing

    void selectBlock(int tick);
    void selectObject(int index);
    void snapMove(const mu::engraving::Page* page);
    void place(const muse::RectF& rect); // the selected thing
    void create();
    muse::String partsOfNewBlock() const;
    QStringList partIds() const;
    void showAddedParts();
    void setObjects(const std::vector<mu::engraving::PageObject>& objects);

    Callbacks m_callbacks;
    bool m_active = false;
    InsertType m_insertType = Staff;

    int m_selectedTick = -1;    // the block that starts here (systems are made again at each layout)
    int m_selectedObject = -1;
    int m_page = -1;            // the last one used
    QStringList m_partsBefore;  // while the instruments are being chosen for the selected block

    mu::engraving::PageObject m_style; // for the next objects

    Action m_action = Action::None;
    size_t m_handle = 0;
    bool m_moved = false;
    muse::PointF m_pressPos;
    muse::RectF m_startRect;
    muse::RectF m_rect;         // where the thing goes
    std::vector<muse::PointF> m_penPoints;
    std::vector<muse::LineF> m_guides;
};
}
