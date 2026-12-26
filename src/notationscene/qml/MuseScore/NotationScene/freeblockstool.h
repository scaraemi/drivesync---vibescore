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
#include <optional>
#include <vector>

#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QTextCharFormat>
#include <QVariantList>
#include <QVariantMap>

#include "draw/painter.h"
#include "draw/types/geometry.h"
#include "global/io/path.h"

#include "engraving/dom/pageobject.h"
#include "engraving/editing/editfreeblocks.h"
#include "notation/inotation.h"

class QQuickTextDocument;
class QTextCursor;
class QTextDocument;

namespace mu::engraving {
class InstrumentName;
class Measure;
class Page;
class Score;
class System;
}

namespace mu::notation {
//! "Arrange" in the notation view: the page is like a slide, the staves (systems), the texts, the shapes and the
//! pictures are objects on it. They are moved (also to another page), resized, rotated, aligned, grouped, copied.
class FreeBlocksTool : public QObject
{
    Q_OBJECT

    Q_PROPERTY(int insertType READ insertType WRITE setInsertType NOTIFY changed)
    Q_PROPERTY(QString insertShape READ insertShape NOTIFY changed)

    Q_PROPERTY(int selectionCount READ selectionCount NOTIFY changed)
    Q_PROPERTY(bool canGroup READ canGroup NOTIFY changed)
    Q_PROPERTY(bool canUngroup READ canUngroup NOTIFY changed)
    Q_PROPERTY(bool canPaste READ canPaste NOTIFY changed)

    Q_PROPERTY(bool hasBlock READ hasBlock NOTIFY changed) // only one, and nothing else
    Q_PROPERTY(bool blockFreeTime READ blockFreeTime WRITE setBlockFreeTime NOTIFY changed)
    Q_PROPERTY(QVariantList blockMeters READ blockMeters NOTIFY changed) // { id, name, numerator, denominator, own }
    Q_PROPERTY(QVariantList blockParts READ blockParts NOTIFY changed) // { id, name, shown }

    Q_PROPERTY(bool hasObject READ hasObject NOTIFY changed)
    Q_PROPERTY(QVariantMap object READ object NOTIFY changed) // the style of the selected objects, or of the next one

    Q_PROPERTY(bool cropping READ cropping WRITE setCropping NOTIFY changed) // the selected picture
    Q_PROPERTY(bool canSelectBelow READ canSelectBelow NOTIFY changed)

    Q_PROPERTY(bool textEditing READ textEditing NOTIFY textEditingChanged)

    Q_PROPERTY(int pagesCount READ pagesCount NOTIFY changed)
    Q_PROPERTY(int pageIndex READ pageIndex NOTIFY changed)
    Q_PROPERTY(bool automaticPageNumber READ automaticPageNumber WRITE setAutomaticPageNumber NOTIFY changed)
    Q_PROPERTY(QVariantMap background READ background NOTIFY changed)
    Q_PROPERTY(QStringList templates READ templates NOTIFY templatesChanged)

    Q_PROPERTY(bool gridVisible READ gridVisible WRITE setGridVisible NOTIFY gridChanged)
    Q_PROPERTY(bool gridSnap READ gridSnap WRITE setGridSnap NOTIFY gridChanged)
    Q_PROPERTY(double gridSize READ gridSize WRITE setGridSize NOTIFY gridChanged) // mm
    Q_PROPERTY(bool musicGridVisible READ musicGridVisible WRITE setMusicGridVisible NOTIFY gridChanged)
    Q_PROPERTY(bool musicGridSnap READ musicGridSnap WRITE setMusicGridSnap NOTIFY gridChanged)

public:
    struct Callbacks {
        std::function<INotationPtr()> notation;
        std::function<double()> scaling;
        std::function<QPointF(const muse::PointF&)> toView;
        std::function<void()> repaint;
        std::function<void()> activeChanged;
        std::function<void(const muse::RectF&)> showRect;
        std::function<void()> selectInstruments;
        //! The window of the files is open while the application goes on
        std::function<void(const std::function<void(const muse::io::path_t&)>& onSelected)> selectImage;
        std::function<void(const std::string& title, const std::string& text)> showError;
        std::function<muse::io::path_t()> dataPath;
    };

    //! What a drag draws. The numbers are used in ArrangeToolbar.qml
    enum InsertType {
        Select = 0, // a drag on blank paper selects what is in the rectangle
        NewStaff,
        FreeStaff,  // without measures
        Text,
        Shape,      // see insertShape
        Line,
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
    QString insertShape() const;
    //! A name of pageobjectshapes.h, or a line: "line:<shape>:<start head>:<end head>".
    //! With objects of that kind selected it changes them
    Q_INVOKABLE void chooseShape(const QString& shape);
    Q_INVOKABLE QVariantList shapes(const QString& category) const;

    int selectionCount() const;
    bool canGroup() const;
    bool canUngroup() const;
    bool canPaste() const;
    Q_INVOKABLE void group();
    Q_INVOKABLE void ungroup();
    //! "left", "center", "right", "top", "middle", "bottom", "horizontally", "vertically" (the last two: distribute).
    //! One thing alone is aligned to the page
    Q_INVOKABLE void align(const QString& where);
    Q_INVOKABLE void changeOrder(const QString& where); // "front", "forward", "backward", "back"
    Q_INVOKABLE void selectAll();
    Q_INVOKABLE void copy();
    Q_INVOKABLE void cut();
    Q_INVOKABLE void paste();
    Q_INVOKABLE void duplicateSelection();
    Q_INVOKABLE void removeSelection();

    bool hasBlock() const;
    bool blockFreeTime() const;
    void setBlockFreeTime(bool freeTime);
    QVariantList blockParts() const;
    Q_INVOKABLE void setBlockPartShown(const QString& id, bool shown);
    //! The time signature of each instrument of the block. "own": it is not that of the score, the barlines do not meet
    QVariantList blockMeters() const;
    Q_INVOKABLE void setBlockMeter(const QString& partId, int numerator, int denominator);
    Q_INVOKABLE void resetBlockMeter(const QString& partId);
    Q_INVOKABLE void openMeters();
    Q_INVOKABLE void selectInstruments();
    Q_INVOKABLE void addMeasures(int count);
    Q_INVOKABLE void writeMusic(); // in the selected staff, like a double click

    bool hasObject() const;
    QVariantMap object() const;
    Q_INVOKABLE void setObjectProperty(const QString& key, const QVariant& value);
    Q_INVOKABLE void setObjectProperties(const QVariantMap& values); // in one step
    Q_INVOKABLE void insertImage();
    Q_INVOKABLE void replaceImage(); // the selected one
    Q_INVOKABLE void restoreImageProportions();
    Q_INVOKABLE void insertPageNumber(); // on every page

    //! The handles change the part of the picture that is seen, a drag moves the picture under it
    bool cropping() const;
    void setCropping(bool cropping);
    Q_INVOKABLE void removeCrop();

    //! What is under the selected thing, where the pointer was pressed (also: another click)
    bool canSelectBelow() const;
    Q_INVOKABLE void selectBelow();

    //! The text is written on the page, in a TextEdit over the object
    bool textEditing() const;
    Q_INVOKABLE void startTextEditing();
    Q_INVOKABLE void finishTextEditing();
    Q_INVOKABLE void attachTextDocument(QQuickTextDocument* document);
    Q_INVOKABLE void setTextSelection(int start, int end);
    Q_INVOKABLE QVariantMap textGeometry() const; // in the view

    int pagesCount() const;
    int pageIndex() const;
    Q_INVOKABLE void goToPage(int index);
    Q_INVOKABLE void addPage();
    Q_INVOKABLE void removePage();
    Q_INVOKABLE void duplicatePage();
    Q_INVOKABLE void movePage(int step); // -1 or 1

    bool automaticPageNumber() const;
    void setAutomaticPageNumber(bool shown);

    QVariantMap background() const;
    Q_INVOKABLE void setBackgroundProperties(const QVariantMap& values);
    Q_INVOKABLE void chooseBackgroundImage();

    //! A page to use again: the staves without their music, the objects and the background
    QStringList templates() const;
    Q_INVOKABLE void saveTemplate(const QString& name);
    Q_INVOKABLE void removeTemplate(const QString& name);
    Q_INVOKABLE void addPageFromTemplate(const QString& name);

    bool gridVisible() const;
    void setGridVisible(bool visible);
    bool gridSnap() const;
    void setGridSnap(bool snap);
    double gridSize() const;
    void setGridSize(double size);
    bool musicGridVisible() const;
    void setMusicGridVisible(bool visible);
    bool musicGridSnap() const;
    void setMusicGridSnap(bool snap);

    void pointerPress(const muse::PointF& pos, Qt::KeyboardModifiers modifiers);
    void pointerMove(const muse::PointF& pos, Qt::KeyboardModifiers modifiers);
    void pointerRelease(const muse::PointF& pos);
    void doubleClick(const muse::PointF& pos);
    bool isPointerDown() const;

    //! Selects what is there, and asks the view to show its options. Without a position: of what is selected
    void openContextMenu(const std::optional<muse::PointF>& pos);
    //! While "Arrange" is off. onStaff: there is a staff too, only a picture is taken
    bool isObjectAt(const muse::PointF& pos, bool behindMusic, bool onStaff) const;

    //! While the music of a staff is written, after a double click on it: outside it is back to the page
    bool isLeavingStaff(const muse::PointF& pos) const;
    bool isInStaff() const;

    bool acceptsKey(int key, Qt::KeyboardModifiers modifiers) const;
    bool keyPress(int key, Qt::KeyboardModifiers modifiers);

    void paint(muse::draw::Painter* painter) const;

signals:
    void changed();
    void gridChanged();
    void templatesChanged();
    void textEditingChanged();
    void textFocusRequested();
    void contextMenuRequested(const QPointF& viewPos);
    void metersRequested();

private:
    enum class Action {
        None, Move, MoveName, Resize, Rotate, Create, Marquee, Crop, MovePicture
    };

    struct Item {
        bool isBlock = false;
        int id = -1; // the tick where the block starts (systems are made again at each layout), or the index of the object
        bool operator==(const Item& o) const { return isBlock == o.isBlock && id == o.id; }
    };

    struct Edges { // where something can be aligned to
        std::vector<double> x;
        std::vector<double> y;
        std::vector<double> centerX;
        std::vector<double> centerY;
    };

    struct MusicGrid {
        muse::RectF rect; // the block
        std::vector<double> barlines;
        std::vector<double> beats;
        std::vector<std::pair<double, double> > staves; // y of the first line, distance of the lines
        std::vector<int> lines;
    };

    mu::engraving::Score* score() const;
    INotationInteractionPtr interaction() const;
    double handleRadius() const;

    mu::engraving::System* systemOf(const Item& item) const;
    mu::engraving::System* selectedSystem() const; // if it is the only thing selected
    const mu::engraving::PageObject* objectOf(const Item& item) const;
    const mu::engraving::PageObject* selectedObject() const; // the same
    std::vector<int> selectedObjects() const;
    std::vector<mu::engraving::System*> selectedSystems() const;
    mu::engraving::System* systemAt(const muse::PointF& pos) const;
    std::vector<int> objectsAt(const muse::PointF& pos, bool behind, bool inside = false) const; // from the top
    int objectAt(const muse::PointF& pos, bool behind, bool inside = false) const; // index, -1: none
    std::vector<Item> itemsAt(const muse::PointF& pos) const; // from the first one that a click takes
    bool isOnStaffLines(const mu::engraving::System* system, const muse::PointF& pos) const;
    mu::engraving::InstrumentName* nameAt(const muse::PointF& pos) const;
    mu::engraving::InstrumentName* movedName() const;
    mu::engraving::Page* pageAt(const muse::PointF& pos) const;
    mu::engraving::Page* currentPage() const;
    bool isBlock(const mu::engraving::System* system) const;
    Item itemOf(const mu::engraving::System* system) const;

    // In canvas coordinates. The rectangle of a line goes from its start to its end
    muse::PointF pagePos(const mu::engraving::PageObject& object) const;
    muse::RectF blockRect(const mu::engraving::System* system) const;
    muse::RectF objectRect(const mu::engraving::PageObject& object) const;
    muse::RectF boundsOf(const Item& item) const; // also of something rotated
    muse::RectF boundsOf(const std::vector<Item>& items) const;
    std::vector<muse::PointF> handles() const; // of the selected thing; the last one of an object rotates it

    std::vector<Item> withGroups(const std::vector<Item>& items) const;
    void select(const std::vector<Item>& items);
    void selectBlock(const mu::engraving::Fraction& tick);
    void selectObject(int index);
    bool isSelected(const Item& item) const;

    Edges edgesOn(const mu::engraving::Page* page, const muse::RectF& near, bool withSelection) const;
    MusicGrid musicGridOf(const mu::engraving::System* system) const;
    muse::PointF snapOffset(const muse::RectF& rect, bool wholeRect, bool withSelection);
    muse::PointF snapped(const muse::PointF& pos);

    void cropTo(const muse::PointF& pos);
    void movePictureTo(const muse::PointF& pos);
    void paintCropping(muse::draw::Painter* painter, const mu::engraving::PageObject& object) const;
    void resizeTo(const muse::PointF& pos, Qt::KeyboardModifiers modifiers);
    mu::engraving::PageObject beingChanged(const mu::engraving::PageObject& object) const;
    mu::engraving::PageObject newObject() const;
    void moveItems(const std::vector<std::pair<Item, muse::PointF> >& moves);
    void create();
    muse::String partsOfNewBlock() const;
    QStringList partIds() const;
    const mu::engraving::Part* partById(const QString& id) const;
    void changeBlockMeter(const QString& partId, const mu::engraving::Fraction& sig);
    void showAddedParts();
    void setObjects(const std::vector<mu::engraving::PageObject>& objects);
    void addObject(const mu::engraving::PageObject& object);
    void apply(mu::engraving::PageObject& object, const QString& key, const QVariant& value) const;
    int nextGroup() const;
    muse::ByteArray loadImage(const QString& path) const;
    void selectImage(const std::function<void(const QString& path)>& onSelected);
    void addImage(const muse::ByteArray& data);
    void setProportions(mu::engraving::PageObject& object) const;

    void formatText(const QString& key, const QVariant& value);
    void onDocumentChanged(int position, int removed, int added);
    QTextCharFormat toFormat(const mu::engraving::PageText::Run& run) const;
    mu::engraving::PageText::Run fromFormat(const QTextCharFormat& format) const;
    mu::engraving::PageText textOfDocument() const;
    mu::engraving::PageText::Run runStyleFor(const mu::engraving::PageObject& object) const;
    QVariantMap textStyle(const mu::engraving::PageText::Run& run, int align, int verticalAlign) const;

    void showPage(int index);
    void copyPageTo(const mu::engraving::Page* from, int to);
    QString templatesPath() const;

    void paintGrids(muse::draw::Painter* painter) const;

    Callbacks m_callbacks;
    bool m_active = false;
    bool m_inStaff = false;
    InsertType m_insertType = Select;
    QString m_insertShape = "rectangle";

    std::vector<Item> m_selection;
    int m_page = -1;            // the last one used
    QStringList m_partsBefore;  // while the instruments are being chosen for the selected block

    // For the next objects
    mu::engraving::PageObject m_style;
    mu::engraving::PageText::Run m_runStyle;
    int m_align = 0;

    int m_editedObject = -1;
    //! The last change of a meter: the next one of the same instrument takes its place
    struct MeterChange {
        QString partId;
        mu::engraving::Fraction tick;
        size_t undoIndex = 0; // 0: none
    };
    MeterChange m_meterChange;

    bool m_newText = false;     // the box has just been drawn
    size_t m_undoBeforeText = 0;
    double m_textScale = 1.0;   // pixels in a point
    double m_viewScale = 1.0;   // when it was started
    QPointer<QTextDocument> m_document;
    int m_textStart = 0;
    int m_textEnd = 0;
    QTextCharFormat m_nextFormat; // chosen without a selection: for what is written next
    int m_nextFormatPos = -1;

    Action m_action = Action::None;
    size_t m_handle = 0;
    bool m_moved = false;
    bool m_addToSelection = false;
    Item m_pressed;
    bool m_wasSelected = false; // the only thing selected, before the click
    bool m_cropping = false;
    muse::RectF m_crop;         // while it changes: see PageObject::crop
    int m_nameTick = -1;        // the name of an instrument that is moved: its system, its staff, which one
    size_t m_nameStaff = 0;
    size_t m_nameIndex = 0;
    muse::PointF m_pressPos;
    muse::RectF m_startRect;
    muse::RectF m_rect;         // where the thing goes
    double m_angle = 0.0;
    std::vector<muse::PointF> m_penPoints;
    std::vector<muse::LineF> m_guides;

    bool m_gridVisible = false;
    bool m_gridSnap = false;
    double m_gridSize = 5.0;
    bool m_musicGridVisible = false;
    bool m_musicGridSnap = true;
};
}
