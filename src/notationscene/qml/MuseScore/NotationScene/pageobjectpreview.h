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

#include <QQuickPaintedItem>
#include <QVariantMap>
#include <qqmlintegration.h>

namespace mu::notation {
//! A shape or a line as it would be on the page, for the buttons of "Arrange"
class PageObjectPreview : public QQuickPaintedItem
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QString shape READ shape WRITE setShape NOTIFY changed) // as in FreeBlocksTool::chooseShape
    Q_PROPERTY(QVariantMap style READ style WRITE setStyle NOTIFY changed) // color, fill, fillEnd, lineWidth, dash, shadow
    Q_PROPERTY(double pixelsPerMm READ pixelsPerMm WRITE setPixelsPerMm NOTIFY changed)

public:
    explicit PageObjectPreview(QQuickItem* parent = nullptr);

    QString shape() const;
    void setShape(const QString& shape);
    QVariantMap style() const;
    void setStyle(const QVariantMap& style);
    double pixelsPerMm() const;
    void setPixelsPerMm(double pixels);

    void paint(QPainter* painter) override;

signals:
    void changed();

private:
    QString m_shape = "rectangle";
    QVariantMap m_style;
    double m_pixelsPerMm = 4.0;
};
}
