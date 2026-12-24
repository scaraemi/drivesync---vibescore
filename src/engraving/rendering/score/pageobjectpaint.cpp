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


#include "pageobjectpaint.h"

#include <cmath>

#include "draw/types/font.h"

#include "dom/mscore.h"
#include "dom/pageobject.h"
#include "dom/score.h"

using namespace muse;
using namespace muse::draw;
using namespace mu::engraving;

void rendering::score::paintPageObject(Painter* painter, const PageObject& object)
{
    const RectF r(object.rect.x() * DPMM, object.rect.y() * DPMM, object.rect.width() * DPMM, object.rect.height() * DPMM);
    const double lineWidth = object.lineWidth * DPMM;

    painter->setPen(Pen(object.color, lineWidth, PenStyle::SolidLine, PenCapStyle::RoundCap, PenJoinStyle::RoundJoin));
    painter->setBrush(object.fill.alpha() > 0 ? Brush(object.fill) : Brush(BrushStyle::NoBrush));

    switch (object.type) {
    case PageObject::Type::Text: {
        if (object.fill.alpha() > 0) {
            painter->fillRect(r, Brush(object.fill));
        }
        Font font(Font::FontFamily(u"Edwin"), Font::Type::Text);
        font.setPointSizeF(object.fontSize);
        font.setBold(object.bold);
        font.setItalic(object.italic);
        painter->setFont(font);
        painter->drawText(r, int(AlignLeft) | int(AlignTop) | int(TextWordWrap) | int(TextDontClip), object.text);
        break;
    }
    case PageObject::Type::Rectangle:
        painter->drawRect(r);
        break;
    case PageObject::Type::Ellipse:
        painter->drawEllipse(r);
        break;
    case PageObject::Type::Line:
    case PageObject::Type::Arrow: {
        const PointF p1 = r.topLeft();
        const PointF p2(r.x() + r.width(), r.y() + r.height());
        const double length = std::hypot(p2.x() - p1.x(), p2.y() - p1.y());
        if (object.type == PageObject::Type::Line || length <= 0.0) {
            painter->drawLine(p1, p2);
            break;
        }
        const double head = std::min((2.0 + 3.0 * object.lineWidth) * DPMM, length);
        const PointF dir((p2.x() - p1.x()) / length, (p2.y() - p1.y()) / length);
        const PointF base(p2.x() - dir.x() * head, p2.y() - dir.y() * head);
        const PointF side(-dir.y() * head * 0.4, dir.x() * head * 0.4);
        painter->drawLine(p1, base);
        painter->setPen(Pen(PenStyle::NoPen));
        painter->setBrush(Brush(object.color));
        const PointF points[] { p2, base + side, base - side };
        painter->drawPolygon(points, 3);
        break;
    }
    case PageObject::Type::Pen: {
        std::vector<PointF> points;
        for (const PointF& p : object.points) {
            points.emplace_back(r.x() + p.x() * r.width(), r.y() + p.y() * r.height());
        }
        if (points.size() > 1) {
            painter->drawPolyline(points.data(), points.size());
        }
        break;
    }
    }
}

void rendering::score::paintPageObjects(Painter* painter, const Score* score, int page, bool behind)
{
    if (score->pageObjects().empty() || !score->isLayoutMode(LayoutMode::PAGE)) {
        return;
    }

    painter->save();
    for (const PageObject& object : score->pageObjects()) {
        if (object.page == page && object.behind == behind) {
            paintPageObject(painter, object);
        }
    }
    painter->restore();
}
