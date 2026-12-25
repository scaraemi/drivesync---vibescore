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

#include <algorithm>
#include <cmath>
#include <list>
#include <mutex>

#ifndef NO_QT_SUPPORT
#include <QImage>
#include <QPainter>
#include <QPixmap>
#endif

#include "draw/iimageprovider.h"
#include "draw/types/painterpath.h"
#include "modularity/ioc.h"

#include "dom/mscore.h"
#include "dom/page.h"
#include "dom/pageobject.h"
#include "dom/score.h"

#include "pageobjectshapes.h"
#include "pageobjecttext.h"

using namespace muse;
using namespace muse::draw;
using namespace mu::engraving;
using namespace mu::engraving::rendering::score;

static Color withOpacity(Color color, double opacity)
{
    color.setAlpha(int(std::lround(color.alpha() * std::clamp(opacity, 0.0, 1.0))));
    return color;
}

static Color mixed(const Color& a, const Color& b, double t)
{
    auto mix = [t](int x, int y) { return int(std::lround(x + (y - x) * t)); };
    return Color(mix(a.red(), b.red()), mix(a.green(), b.green()), mix(a.blue(), b.blue()), mix(a.alpha(), b.alpha()));
}

static PainterPath pathOf(const std::vector<ShapeContour>& contours, bool onlyClosed)
{
    PainterPath path;
    for (const ShapeContour& contour : contours) {
        if (contour.points.size() < 2 || (onlyClosed && !contour.closed)) {
            continue;
        }
        path.moveTo(contour.points.front());
        for (size_t i = 1; i < contour.points.size(); ++i) {
            path.lineTo(contour.points[i]);
        }
        if (contour.closed) {
            path.lineTo(contour.points.front());
        }
    }
    return path;
}

//! The part of the polygon on the positive side of a line: direction * p >= start
static std::vector<PointF> cut(const std::vector<PointF>& points, const PointF& direction, double start)
{
    auto side = [&](const PointF& p) { return p.x() * direction.x() + p.y() * direction.y() - start; };
    std::vector<PointF> result;
    for (size_t i = 0; i < points.size(); ++i) {
        const PointF& a = points[i];
        const PointF& b = points[(i + 1) % points.size()];
        const double sa = side(a);
        const double sb = side(b);
        if (sa >= 0.0) {
            result.push_back(a);
        }
        if ((sa > 0.0 && sb < 0.0) || (sa < 0.0 && sb > 0.0)) {
            const double t = sa / (sa - sb);
            result.emplace_back(a.x() + (b.x() - a.x()) * t, a.y() + (b.y() - a.y()) * t);
        }
    }
    return result;
}

//! In strips: the painter has only plain colours, on every output
static void fillWithGradient(Painter* painter, const std::vector<ShapeContour>& contours, const RectF& rect, const Color& from,
                             const Color& to, double angle)
{
    static constexpr int STRIPS = 96;

    const PointF direction(std::cos(angle * M_PI / 180.0), std::sin(angle * M_PI / 180.0));
    double min = 0.0;
    double max = 0.0;
    bool first = true;
    for (const PointF& p : { rect.topLeft(), rect.topRight(), rect.bottomLeft(), rect.bottomRight() }) {
        const double d = p.x() * direction.x() + p.y() * direction.y();
        min = first ? d : std::min(min, d);
        max = first ? d : std::max(max, d);
        first = false;
    }

    // Opaque strips go on to the end, each over the one before: no gaps between them
    const bool opaque = from.alpha() == 255 && to.alpha() == 255;
    const PointF back(-direction.x(), -direction.y());

    painter->setNoPen();
    for (int i = 0; i < STRIPS; ++i) {
        const double start = min + (max - min) * i / STRIPS;
        const double end = min + (max - min) * (i + 1) / STRIPS;
        std::vector<ShapeContour> strip;
        for (const ShapeContour& contour : contours) {
            if (!contour.closed) {
                continue;
            }
            std::vector<PointF> points = i == 0 ? contour.points : cut(contour.points, direction, start);
            if (!opaque) {
                points = cut(points, back, -end);
            }
            if (points.size() > 2) {
                strip.push_back({ points, true });
            }
        }
        painter->fillPath(pathOf(strip, true), Brush(mixed(from, to, (i + 0.5) / STRIPS)));
    }
}

static Pen penOf(const PageObject& object, const Color& color)
{
    Pen pen(color, object.lineWidth * DPMM, PenStyle::SolidLine, PenCapStyle::RoundCap, PenJoinStyle::RoundJoin);
    // In line widths
    switch (object.dash) {
    case 1:
        pen.setCapStyle(PenCapStyle::FlatCap);
        pen.setDashPattern({ 4.0, 3.0 });
        break;
    case 2:
        pen.setDashPattern({ 0.1, 2.4 });
        break;
    case 3:
        pen.setCapStyle(PenCapStyle::FlatCap);
        pen.setDashPattern({ 5.0, 2.5, 1.0, 2.5 });
        break;
    default:
        break;
    }
    return pen;
}

//! The point is the end of the line; returns how much shorter the line has to be
static double headLength(const PageObject& object, PageObject::ArrowHead head)
{
    const double size = (2.0 + 3.0 * object.lineWidth) * DPMM;
    return head == PageObject::ArrowHead::Triangle ? size * 0.9 : head == PageObject::ArrowHead::Circle ? size * 0.35 : 0.0;
}

static void paintHead(Painter* painter, const PageObject& object, PageObject::ArrowHead head, const PointF& tip, const PointF& from,
                      const Color& color)
{
    const double length = std::hypot(tip.x() - from.x(), tip.y() - from.y());
    if (head == PageObject::ArrowHead::None || length <= 0.0) {
        return;
    }
    const double size = (2.0 + 3.0 * object.lineWidth) * DPMM;
    const PointF dir((tip.x() - from.x()) / length, (tip.y() - from.y()) / length);
    const PointF side(-dir.y() * size * 0.42, dir.x() * size * 0.42);
    const PointF base(tip.x() - dir.x() * size, tip.y() - dir.y() * size);

    switch (head) {
    case PageObject::ArrowHead::Triangle: {
        painter->setNoPen();
        painter->setBrush(Brush(color));
        const PointF points[] { tip, base + side, base - side };
        painter->drawPolygon(points, 3);
        break;
    }
    case PageObject::ArrowHead::Circle:
        painter->setNoPen();
        painter->setBrush(Brush(color));
        painter->drawEllipse(tip, size * 0.35, size * 0.35);
        break;
    case PageObject::ArrowHead::Open:
    case PageObject::ArrowHead::Bar: {
        painter->setPen(Pen(color, object.lineWidth * DPMM, PenStyle::SolidLine, PenCapStyle::RoundCap, PenJoinStyle::RoundJoin));
        painter->setBrush(Brush(BrushStyle::NoBrush));
        if (head == PageObject::ArrowHead::Open) {
            const PointF points[] { base + side, tip, base - side };
            painter->drawPolyline(points, 3);
        } else {
            painter->drawLine(tip + side, tip - side);
        }
        break;
    }
    case PageObject::ArrowHead::None:
        break;
    }
}

static void paintLine(Painter* painter, const PageObject& object, const Color& color)
{
    std::vector<PointF> points = linePoints(object.shape, PointF(object.rect.width() * DPMM, object.rect.height() * DPMM));
    const PointF start = points.front();
    const PointF end = points.back();
    const double size = (2.0 + 3.0 * object.lineWidth) * DPMM;

    // On a curve a head points as the part of the line that it covers, not as its last bit
    auto directionFrom = [&points, size](bool atEnd) {
        const PointF& tip = atEnd ? points.back() : points.front();
        PointF from = tip;
        for (size_t i = 1; i < points.size(); ++i) {
            const PointF& p = atEnd ? points[points.size() - 1 - i] : points[i];
            const bool isCorner = points.size() < 6; // straight parts
            from = p;
            const double distance = std::hypot(p.x() - tip.x(), p.y() - tip.y());
            if (distance >= size || (isCorner && distance > 0.01)) {
                break;
            }
        }
        return from;
    };
    const PointF startFrom = directionFrom(false);
    const PointF endFrom = directionFrom(true);

    // The line stops inside the head
    auto shorten = [](std::vector<PointF>& line, const PointF& from, double by) { // at the end
        const PointF tip = line.back();
        const double length = std::hypot(from.x() - tip.x(), from.y() - tip.y());
        if (by <= 0.0 || length <= by) {
            return;
        }
        while (line.size() > 1 && std::hypot(line.back().x() - tip.x(), line.back().y() - tip.y()) < by) {
            line.pop_back();
        }
        line.emplace_back(tip.x() + (from.x() - tip.x()) * by / length, tip.y() + (from.y() - tip.y()) * by / length);
    };
    shorten(points, endFrom, headLength(object, object.endHead));
    std::reverse(points.begin(), points.end());
    shorten(points, startFrom, headLength(object, object.startHead));
    std::reverse(points.begin(), points.end());

    painter->setPen(penOf(object, color));
    painter->setBrush(Brush(BrushStyle::NoBrush));
    painter->drawPolyline(points.data(), points.size());
    paintHead(painter, object, object.startHead, start, startFrom, color);
    paintHead(painter, object, object.endHead, end, endFrom, color);
}

#ifndef NO_QT_SUPPORT
//! Decoded, with the crop and the opacity in it: the painter has no opacity, and the same picture has to come out on the
//! screen, in the PDF and in the images. Decoding a photo takes long, so the last ones are kept.
//! The pages can be painted in another thread
static QPixmap pictureOf(const ByteArray& image, const RectF& crop, double opacity)
{
    struct Picture {
        ByteArray image; // the bytes are shared by the copies of the object (undo...)
        QRect part;
        int alpha = 255;
        QPixmap pixmap;
    };
    static constexpr qint64 MAX_BYTES = 400 * 1024 * 1024;
    // Never destroyed: a pixmap cannot be, after the application is
    static std::list<Picture>& pictures = *new std::list<Picture>();
    static std::mutex mutex;

    if (image.empty()) {
        return QPixmap();
    }
    const std::lock_guard<std::mutex> lock(mutex);

    auto find = [&](const QRect& part, int alpha) {
        const auto it = std::find_if(pictures.begin(), pictures.end(), [&](const Picture& p) {
            return p.image.constData() == image.constData() && p.part == part && p.alpha == alpha;
        });
        if (it != pictures.end()) {
            pictures.splice(pictures.begin(), pictures, it); // the last one used
        }
        return it != pictures.end();
    };
    auto add = [&](const QRect& part, int alpha, const QPixmap& pixmap) {
        pictures.push_front({ image, part, alpha, pixmap });
        qint64 bytes = 0;
        for (auto it = pictures.begin(); it != pictures.end();) {
            bytes += qint64(it->pixmap.width()) * it->pixmap.height() * 4;
            it = bytes > MAX_BYTES && it != pictures.begin() ? pictures.erase(it) : std::next(it);
        }
    };

    if (!find(QRect(), 255)) {
        add(QRect(), 255, QPixmap::fromImage(QImage::fromData(image.toQByteArrayNoCopy())));
    }
    const QPixmap whole = pictures.front().pixmap;
    const int alpha = int(std::lround(255 * std::clamp(opacity, 0.0, 1.0)));
    const QRect part = QRectF(crop.x() * whole.width(), crop.y() * whole.height(), crop.width() * whole.width(),
                              crop.height() * whole.height()).toAlignedRect().intersected(whole.rect());
    if (part.isEmpty() || (alpha == 255 && part == whole.rect())) {
        return whole;
    }
    if (!find(part, alpha)) {
        QImage picture = whole.toImage().copy(part).convertToFormat(QImage::Format_ARGB32_Premultiplied);
        if (alpha < 255) {
            QPainter painter(&picture);
            painter.setCompositionMode(QPainter::CompositionMode_DestinationIn);
            painter.fillRect(picture.rect(), QColor(0, 0, 0, alpha));
        }
        add(part, alpha, QPixmap::fromImage(std::move(picture)));
    }
    return pictures.front().pixmap;
}

#else
static Pixmap pictureOf(const ByteArray& image, const RectF&, double)
{
    auto provider = modularity::globalIoc()->resolve<IImageProvider>("engraving");
    const std::shared_ptr<Pixmap> pixmap = provider && !image.empty() ? provider->createPixmap(image) : nullptr;
    return pixmap ? *pixmap : Pixmap();
}

#endif

static void paintImage(Painter* painter, const PageObject& object, const RectF& rect)
{
    const auto picture = pictureOf(object.image, object.crop, object.opacity);
    if (picture.isNull() || rect.width() <= 0.0 || rect.height() <= 0.0) {
        return;
    }
    painter->save();
    painter->translate(rect.topLeft());
    painter->scale(rect.width() / picture.width(), rect.height() / picture.height());
    painter->drawPixmap(PointF(), picture);
    painter->restore();
}

static void paintText(Painter* painter, const PageObject& object, int pageNumber)
{
    const RectF box = textBox(object);
    const PageTextLayout layout = layoutPageText(object.text, box.width() * DPMM, pageNumber);
    const double y = box.y() * DPMM + (box.height() * DPMM - layout.height) * 0.5 * object.text.verticalAlign;

    painter->setBrush(Brush(BrushStyle::NoBrush));
    for (const PageTextLine& line : layout.lines) {
        for (const PageTextPiece& piece : line.pieces) {
            painter->setFont(fontOf(*piece.run));
            painter->setPen(Pen(withOpacity(piece.run->color, object.opacity)));
            painter->drawText(PointF(box.x() * DPMM + piece.x, y + line.baseline), piece.text);
        }
    }
}

void rendering::score::paintPageObject(Painter* painter, const PageObject& object, const PageObjectPaintOptions& options)
{
    if (object.type == PageObject::Type::Background) {
        if (object.fillEnd.alpha() > 0) {
            const RectF& r = options.pageRect;
            fillWithGradient(painter, { { { r.topLeft(), r.topRight(), r.bottomRight(), r.bottomLeft() }, true } }, r, object.fill,
                             object.fillEnd, object.gradientAngle);
        } else if (object.fill.alpha() > 0) {
            painter->fillRect(options.pageRect, Brush(object.fill));
        }
        const auto picture = pictureOf(object.image, object.crop, object.opacity);
        if (!picture.isNull()) {
            // It covers the page, without being stretched
            const double scale = std::max(options.pageRect.width() / picture.width(), options.pageRect.height() / picture.height());
            const double w = picture.width() * scale;
            const double h = picture.height() * scale;
            painter->save();
            painter->setClipRect(options.pageRect);
            paintImage(painter, object, RectF(options.pageRect.center().x() - w / 2, options.pageRect.center().y() - h / 2, w, h));
            painter->restore();
        }
        return;
    }

    const double width = object.rect.width() * DPMM;
    const double height = object.rect.height() * DPMM;

    painter->save();
    painter->translate(PointF(object.rect.x() * DPMM, object.rect.y() * DPMM));
    if (object.rotation != 0.0 && !object.isLine()) {
        painter->translate(PointF(width / 2, height / 2));
        painter->rotate(object.rotation);
        painter->translate(PointF(-width / 2, -height / 2));
    }

    const Color outline = withOpacity(object.color, object.opacity);
    const Color fill = withOpacity(object.fill, object.opacity);
    const Color fillEnd = withOpacity(object.fillEnd, object.opacity);

    std::vector<ShapeContour> contours;
    switch (object.type) {
    case PageObject::Type::Shape:
        contours = shapeContours(object.shape, width, height);
        break;
    case PageObject::Type::Text:
    case PageObject::Type::Image:
        contours = shapeContours(u"rectangle", width, height);
        break;
    case PageObject::Type::Pen: {
        ShapeContour contour;
        contour.closed = false;
        for (const PointF& p : object.points) {
            contour.points.emplace_back(p.x() * width, p.y() * height);
        }
        contours.push_back(contour);
        break;
    }
    case PageObject::Type::Line:
    case PageObject::Type::Background:
        break;
    }

    // A text has no outline: its colour is the one of the characters
    const bool hasOutline = object.type != PageObject::Type::Text && object.color.alpha() > 0 && object.lineWidth > 0.0;
    const bool hasFill = object.fill.alpha() > 0;

    if (object.shadow) {
        // Wider and fainter each time: a soft edge
        static constexpr int LAYERS = 5;
        const Color shadow = withOpacity(Color(0, 0, 0, 22), object.opacity);
        painter->save();
        painter->translate(PointF(0.9 * DPMM, 0.9 * DPMM));
        for (int i = 0; i < LAYERS; ++i) {
            const double spread = (0.1 + 0.35 * i) * DPMM;
            const Pen pen(shadow, (hasOutline ? object.lineWidth * DPMM : 0.0) + spread, PenStyle::SolidLine, PenCapStyle::RoundCap,
                          PenJoinStyle::RoundJoin);
            if (object.isLine()) {
                const std::vector<PointF> points = linePoints(object.shape, PointF(width, height));
                painter->setPen(pen);
                painter->setBrush(Brush(BrushStyle::NoBrush));
                painter->drawPolyline(points.data(), points.size());
            } else if (object.type != PageObject::Type::Text || hasFill) {
                if (hasFill || object.type == PageObject::Type::Image) {
                    painter->setPen(pen);
                    painter->setBrush(Brush(shadow));
                    painter->drawPath(pathOf(contours, true));
                } else {
                    painter->strokePath(pathOf(contours, false), pen);
                }
            }
        }
        painter->restore();
    }

    if (object.isLine()) {
        paintLine(painter, object, outline);
        painter->restore();
        return;
    }

    if (hasFill) {
        if (object.fillEnd.alpha() > 0) {
            fillWithGradient(painter, contours, RectF(0.0, 0.0, width, height), fill, fillEnd, object.gradientAngle);
        } else {
            painter->fillPath(pathOf(contours, true), Brush(fill));
        }
    }

    if (object.type == PageObject::Type::Image) {
        paintImage(painter, object, RectF(0.0, 0.0, width, height));
    }

    if (hasOutline) {
        painter->setBrush(Brush(BrushStyle::NoBrush));
        painter->strokePath(pathOf(contours, false), penOf(object, outline));
    }

    if (object.canHaveText() && options.withText) {
        paintText(painter, object, options.pageNumber);
    }

    painter->restore();
}

static bool isOnPage(const PageObject& object, int page)
{
    return object.page == page || object.page == PageObject::EVERY_PAGE;
}

void rendering::score::paintPageBackground(Painter* painter, const Score* score, int page, const RectF& pageRect)
{
    if (!score->isLayoutMode(LayoutMode::PAGE)) {
        return;
    }
    // The one of the page, or else the one of every page
    const PageObject* background = nullptr;
    for (const PageObject& object : score->pageObjects()) {
        if (object.type == PageObject::Type::Background && isOnPage(object, page) && (!background || object.page == page)) {
            background = &object;
        }
    }
    if (background) {
        PageObjectPaintOptions options;
        options.pageRect = pageRect;
        painter->save();
        paintPageObject(painter, *background, options);
        painter->restore();
    }
}

void rendering::score::paintPageObjects(Painter* painter, const Score* score, int page, bool behind)
{
    if (score->pageObjects().empty() || !score->isLayoutMode(LayoutMode::PAGE)) {
        return;
    }

    PageObjectPaintOptions options;
    options.pageNumber = page + 1 + score->pageNumberOffset();

    painter->save();
    const std::vector<PageObject>& objects = score->pageObjects();
    for (size_t i = 0; i < objects.size(); ++i) {
        const PageObject& object = objects[i];
        if (object.type != PageObject::Type::Background && isOnPage(object, page) && object.behind == behind) {
            options.withText = int(i) != score->editedPageObject();
            paintPageObject(painter, object, options);
        }
    }
    painter->restore();
}
