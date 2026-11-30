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

#include <vector>

#include <QColor>
#include <QDateTime>
#include <QPointF>
#include <QString>

namespace mu::analysis {
//! One object of an analysis layer. Positions are in staff spaces, relative to the anchor: the left edge of the
//! measure at the top line of the staff. The first point is where the object was started.
struct AnalysisObject {
    enum class Shape {
        Pen,
        Line,
        Arrow,
        Circle,
        Text,
        Symbol,
        // Added later: two points, the corners (or ends) of the dragged rectangle
        Rectangle,
        Highlight,   // a translucent box over notes
        Triangle,
        DoubleArrow,
        Curve,       // an arc from one point to the other, like a slur
        Bracket,     // a square bracket under (or over) a group
        // Two points as well
        Diamond,
        Pentagon,
        Hexagon,
        Star,
        Callout,     // a speech bubble, its tail at the bottom left
        CurvedArrow,
        Cross,
        Spline,      // a smooth curve through the points clicked (closed: through the first again)
    };

    enum class Dash {
        Solid,
        Dashed,
        Dotted,
    };

    enum class Align {
        Left,
        Center,
        Right,
    };

    //! Closed shapes, which can be filled
    static bool isClosed(Shape s)
    {
        switch (s) {
        case Shape::Circle: case Shape::Rectangle: case Shape::Highlight: case Shape::Triangle: case Shape::Diamond:
        case Shape::Pentagon: case Shape::Hexagon: case Shape::Star: case Shape::Callout:
            return true;
        default:
            return false;
        }
    }

    QString id;
    Shape shape = Shape::Pen;
    QColor color = Qt::red;
    double width = 0.25;          // staff spaces
    int tickNum = 0;              // the measure: its start tick, a fraction
    int tickDen = 1;
    int staff = 0;
    std::vector<QPointF> points;  // staff spaces from the anchor
    QString text;                 // Text, Symbol
    double textSize = 2.0;        // staff spaces (height)

    // Style (added later; defaults = how older files look)
    double rotation = 0.0;        // degrees, clockwise, around the centre of the bounds
    QColor fill;                  // invalid: not filled
    double opacity = 1.0;         // 0..1
    Dash dash = Dash::Solid;
    bool bold = false;            // Text
    bool italic = false;
    bool underline = false;
    QString fontFamily;           // empty: the app's font
    Align align = Align::Left;
    bool closed = false;
    bool sharp = false;           // Spline: straight segments between the points (corners), not a smooth curve          // Spline: through the first point again (then it can be filled)

    bool canFill() const { return (isClosed(shape) && shape != Shape::Highlight) || (shape == Shape::Spline && closed); }
};

//! One person's layer on one score: "<score>.<author id>.vsanalysis", JSON
struct AnalysisLayerFile {
    QString authorId;
    QString authorName;
    QDateTime modified;
    std::vector<AnalysisObject> objects;

    static bool load(const QString& path, AnalysisLayerFile& layer, QString* error = nullptr);
    bool save(const QString& path, QString* error = nullptr) const;

    //! "<dir>/<name>.mscz" -> "<dir>/<name>.<authorId>.vsanalysis"
    static QString pathFor(const QString& scorePath, const QString& authorId);
    //! The layers next to a score
    static QStringList pathsFor(const QString& scorePath);
};
}
