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
#include "analysisdocument.h"

#include <algorithm>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

using namespace mu::analysis;

static constexpr int FORMAT_VERSION = 1;

static QString shapeName(AnalysisObject::Shape shape)
{
    switch (shape) {
    case AnalysisObject::Shape::Pen: return "pen";
    case AnalysisObject::Shape::Line: return "line";
    case AnalysisObject::Shape::Arrow: return "arrow";
    case AnalysisObject::Shape::Circle: return "circle";
    case AnalysisObject::Shape::Rectangle: return "rectangle";
    case AnalysisObject::Shape::Highlight: return "highlight";
    case AnalysisObject::Shape::Triangle: return "triangle";
    case AnalysisObject::Shape::DoubleArrow: return "doublearrow";
    case AnalysisObject::Shape::Curve: return "curve";
    case AnalysisObject::Shape::Bracket: return "bracket";
    case AnalysisObject::Shape::Diamond: return "diamond";
    case AnalysisObject::Shape::Pentagon: return "pentagon";
    case AnalysisObject::Shape::Hexagon: return "hexagon";
    case AnalysisObject::Shape::Star: return "star";
    case AnalysisObject::Shape::Callout: return "callout";
    case AnalysisObject::Shape::CurvedArrow: return "curvedarrow";
    case AnalysisObject::Shape::Cross: return "cross";
    case AnalysisObject::Shape::Spline: return "spline";
    case AnalysisObject::Shape::Text: return "text";
    case AnalysisObject::Shape::Symbol: return "symbol";
    }
    return "pen";
}

static bool shapeFromName(const QString& name, AnalysisObject::Shape& shape)
{
    static const QList<QPair<QString, AnalysisObject::Shape> > shapes {
        { "pen", AnalysisObject::Shape::Pen }, { "line", AnalysisObject::Shape::Line },
        { "arrow", AnalysisObject::Shape::Arrow }, { "circle", AnalysisObject::Shape::Circle },
        { "rectangle", AnalysisObject::Shape::Rectangle }, { "highlight", AnalysisObject::Shape::Highlight },
        { "triangle", AnalysisObject::Shape::Triangle }, { "doublearrow", AnalysisObject::Shape::DoubleArrow },
        { "curve", AnalysisObject::Shape::Curve }, { "bracket", AnalysisObject::Shape::Bracket },
        { "diamond", AnalysisObject::Shape::Diamond }, { "pentagon", AnalysisObject::Shape::Pentagon },
        { "hexagon", AnalysisObject::Shape::Hexagon }, { "star", AnalysisObject::Shape::Star },
        { "callout", AnalysisObject::Shape::Callout }, { "curvedarrow", AnalysisObject::Shape::CurvedArrow },
        { "cross", AnalysisObject::Shape::Cross }, { "spline", AnalysisObject::Shape::Spline },
        { "text", AnalysisObject::Shape::Text }, { "symbol", AnalysisObject::Shape::Symbol },
    };
    for (const auto& [n, s] : shapes) {
        if (n == name) {
            shape = s;
            return true;
        }
    }
    return false; // a shape of a newer version: skipped
}

bool AnalysisLayerFile::load(const QString& path, AnalysisLayerFile& layer, QString* error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error) {
            *error = file.errorString();
        }
        return false;
    }

    QJsonParseError parseError;
    const QJsonObject root = QJsonDocument::fromJson(file.readAll(), &parseError).object();
    if (parseError.error != QJsonParseError::NoError) {
        if (error) {
            *error = parseError.errorString();
        }
        return false;
    }

    layer.authorId = root.value("authorId").toString();
    layer.authorName = root.value("author").toString();
    layer.modified = QDateTime::fromString(root.value("modified").toString(), Qt::ISODate);
    layer.objects.clear();

    for (const QJsonValue& v : root.value("objects").toArray()) {
        const QJsonObject o = v.toObject();
        AnalysisObject obj;
        if (!shapeFromName(o.value("shape").toString(), obj.shape)) {
            continue;
        }
        obj.id = o.value("id").toString();
        obj.color = QColor(o.value("color").toString());
        obj.width = o.value("width").toDouble(0.25);
        obj.tickNum = o.value("tick").toArray().at(0).toInt();
        obj.tickDen = qMax(1, o.value("tick").toArray().at(1).toInt(1));
        obj.staff = o.value("staff").toInt();
        obj.text = o.value("text").toString();
        obj.textSize = o.value("textSize").toDouble(2.0);
        obj.rotation = o.value("rotation").toDouble(0.0);
        if (o.contains("fill")) {
            obj.fill = QColor(o.value("fill").toString());
        }
        obj.opacity = std::clamp(o.value("opacity").toDouble(1.0), 0.05, 1.0);
        const QString dash = o.value("dash").toString();
        obj.dash = dash == "dashed" ? AnalysisObject::Dash::Dashed : dash == "dotted" ? AnalysisObject::Dash::Dotted
                   : AnalysisObject::Dash::Solid;
        obj.closed = o.value("closed").toBool();
        obj.sharp = o.value("sharp").toBool();
        obj.bold = o.value("bold").toBool();
        obj.italic = o.value("italic").toBool();
        obj.underline = o.value("underline").toBool();
        obj.fontFamily = o.value("font").toString();
        const QString align = o.value("align").toString();
        obj.align = align == "center" ? AnalysisObject::Align::Center : align == "right" ? AnalysisObject::Align::Right
                    : AnalysisObject::Align::Left;
        const QJsonArray points = o.value("points").toArray();
        for (int i = 0; i + 1 < points.size(); i += 2) {
            obj.points.emplace_back(points.at(i).toDouble(), points.at(i + 1).toDouble());
        }
        if (!obj.points.empty()) {
            layer.objects.push_back(obj);
        }
    }
    return true;
}

bool AnalysisLayerFile::save(const QString& path, QString* error) const
{
    QJsonArray objectsJson;
    for (const AnalysisObject& obj : objects) {
        QJsonArray points;
        for (const QPointF& p : obj.points) {
            // 3 decimals of a staff space: enough, and the files stay small
            points.append(qRound(p.x() * 1000) / 1000.0);
            points.append(qRound(p.y() * 1000) / 1000.0);
        }
        QJsonObject o {
            { "id", obj.id },
            { "shape", shapeName(obj.shape) },
            { "color", obj.color.name(QColor::HexArgb) },
            { "width", obj.width },
            { "tick", QJsonArray { obj.tickNum, obj.tickDen } },
            { "staff", obj.staff },
            { "points", points },
        };
        if (!obj.text.isEmpty()) {
            o.insert("text", obj.text);
            o.insert("textSize", obj.textSize);
        }
        // Only what differs from the defaults
        if (obj.rotation != 0.0) {
            o.insert("rotation", qRound(obj.rotation * 10) / 10.0);
        }
        if (obj.fill.isValid()) {
            o.insert("fill", obj.fill.name(QColor::HexArgb));
        }
        if (obj.opacity < 1.0) {
            o.insert("opacity", qRound(obj.opacity * 100) / 100.0);
        }
        if (obj.dash != AnalysisObject::Dash::Solid) {
            o.insert("dash", obj.dash == AnalysisObject::Dash::Dashed ? "dashed" : "dotted");
        }
        if (obj.sharp) {
            o.insert("sharp", true);
        }
        if (obj.closed) {
            o.insert("closed", true);
        }
        if (obj.bold) {
            o.insert("bold", true);
        }
        if (obj.italic) {
            o.insert("italic", true);
        }
        if (obj.underline) {
            o.insert("underline", true);
        }
        if (!obj.fontFamily.isEmpty()) {
            o.insert("font", obj.fontFamily);
        }
        if (obj.align != AnalysisObject::Align::Left) {
            o.insert("align", obj.align == AnalysisObject::Align::Center ? "center" : "right");
        }
        objectsJson.append(o);
    }

    const QJsonObject root {
        { "format", "vibescore-analysis" },
        { "version", FORMAT_VERSION },
        { "authorId", authorId },
        { "author", authorName },
        { "modified", modified.toUTC().toString(Qt::ISODate) },
        { "objects", objectsJson },
    };

    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        if (error) {
            *error = file.errorString();
        }
        return false;
    }
    file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    if (!file.commit()) {
        if (error) {
            *error = file.errorString();
        }
        return false;
    }
    return true;
}

QString AnalysisLayerFile::pathFor(const QString& scorePath, const QString& authorId)
{
    const QFileInfo score(scorePath);
    return score.absolutePath() + "/" + score.completeBaseName() + "." + authorId + ".vsanalysis";
}

QStringList AnalysisLayerFile::pathsFor(const QString& scorePath)
{
    const QFileInfo score(scorePath);
    QStringList paths;
    // "<name>.<id>.vsanalysis": exactly one more dot than the score's name
    const QString prefix = score.completeBaseName() + ".";
    for (const QFileInfo& f : QDir(score.absolutePath()).entryInfoList({ prefix + "*.vsanalysis" }, QDir::Files)) {
        const QString middle = f.fileName().mid(prefix.size()).chopped(QStringLiteral(".vsanalysis").size());
        if (!middle.isEmpty() && !middle.contains('.')) {
            paths << f.absoluteFilePath();
        }
    }
    return paths;
}
