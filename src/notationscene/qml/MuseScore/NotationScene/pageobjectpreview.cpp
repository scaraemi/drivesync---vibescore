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

#include "pageobjectpreview.h"

#include <algorithm>

#include <QColor>

#include "draw/painter.h"

#include "engraving/dom/mscore.h"
#include "engraving/dom/pageobject.h"
#include "engraving/rendering/score/pageobjectpaint.h"

using namespace muse;
using namespace muse::draw;
using namespace mu::notation;
using namespace mu::engraving;

PageObjectPreview::PageObjectPreview(QQuickItem* parent)
    : QQuickPaintedItem(parent)
{
    setAntialiasing(true);
    connect(this, &PageObjectPreview::changed, this, [this]() { update(); });
}

QString PageObjectPreview::shape() const
{
    return m_shape;
}

void PageObjectPreview::setShape(const QString& shape)
{
    if (m_shape != shape) {
        m_shape = shape;
        emit changed();
    }
}

QVariantMap PageObjectPreview::style() const
{
    return m_style;
}

void PageObjectPreview::setStyle(const QVariantMap& style)
{
    if (m_style != style) {
        m_style = style;
        emit changed();
    }
}

double PageObjectPreview::pixelsPerMm() const
{
    return m_pixelsPerMm;
}

void PageObjectPreview::setPixelsPerMm(double pixels)
{
    if (m_pixelsPerMm != pixels && pixels > 0.0) {
        m_pixelsPerMm = pixels;
        emit changed();
    }
}

void PageObjectPreview::paint(QPainter* qp)
{
    auto color = [this](const char* key, const Color& byDefault) {
        const QColor c = m_style.value(key).value<QColor>();
        return c.isValid() ? Color::fromQColor(c) : byDefault;
    };

    PageObject object;
    object.color = color("color", Color(0, 0, 0));
    object.fill = color("fill", Color(0, 0, 0, 0));
    object.fillEnd = color("fillEnd", Color(0, 0, 0, 0));
    object.gradientAngle = m_style.value("gradientAngle", 90.0).toDouble();
    object.lineWidth = m_style.value("lineWidth", 0.4).toDouble();
    object.dash = m_style.value("dash", 0).toInt();
    object.shadow = m_style.value("shadow", false).toBool();

    // The outline inside
    const double margin = std::min(object.lineWidth / 2, 2.0) + (object.shadow ? 1.0 : 0.2);
    const double width = this->width() / m_pixelsPerMm;
    const double height = this->height() / m_pixelsPerMm;
    object.rect = RectF(margin, margin, width - 2 * margin, height - 2 * margin);

    if (m_shape.startsWith("line:")) {
        const QStringList parts = m_shape.split(':');
        object.type = PageObject::Type::Line;
        object.shape = String::fromQString(parts.value(1));
        object.startHead = PageObject::ArrowHead(std::clamp(parts.value(2).toInt(), 0, 4));
        object.endHead = PageObject::ArrowHead(std::clamp(parts.value(3).toInt(), 0, 4));
        if (parts.value(1) == "flat") {
            object.shape = String();
            object.rect = RectF(margin, height / 2, width - 2 * margin, 0.0);
        }
    } else {
        object.type = PageObject::Type::Shape;
        object.shape = String::fromQString(m_shape);
    }

    muse::draw::Painter painter(qp, "pageobjectpreview");
    painter.setAntialiasing(true);
    painter.scale(m_pixelsPerMm / DPMM, m_pixelsPerMm / DPMM);
    rendering::score::paintPageObject(&painter, object, {});
}
