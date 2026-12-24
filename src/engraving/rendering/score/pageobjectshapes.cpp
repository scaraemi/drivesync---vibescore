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

#include "pageobjectshapes.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <string>

using namespace mu::engraving;
using namespace mu::engraving::rendering::score;

static constexpr double RAD = M_PI / 180.0;

namespace {
//! Everything becomes short segments: enough for the size of a page
class Builder
{
public:
    Builder(double w, double h)
        : w(w), h(h), m(std::min(w, h)) {}

    const double w;
    const double h;
    const double m; // the short side: for corners that do not stretch

    Builder& move(double x, double y)
    {
        m_contours.push_back({ { PointF(x, y) }, false });
        return *this;
    }

    Builder& line(double x, double y)
    {
        points().emplace_back(x, y);
        return *this;
    }

    //! Angles in degrees: 0 right, 90 down
    Builder& arc(double cx, double cy, double rx, double ry, double from, double to)
    {
        const int steps = std::max(6, int(std::ceil(std::abs(to - from) / 4.0)));
        if (m_contours.empty() || m_contours.back().closed) {
            m_contours.push_back({ {}, false });
        }
        for (int i = 0; i <= steps; ++i) {
            const double a = (from + (to - from) * i / steps) * RAD;
            line(cx + rx * std::cos(a), cy + ry * std::sin(a));
        }
        return *this;
    }

    Builder& cubic(double x1, double y1, double x2, double y2, double x3, double y3)
    {
        const PointF p = points().back();
        static constexpr int STEPS = 24;
        for (int i = 1; i <= STEPS; ++i) {
            const double t = double(i) / STEPS;
            const double u = 1.0 - t;
            line(u * u * u * p.x() + 3 * u * u * t * x1 + 3 * u * t * t * x2 + t * t * t * x3,
                 u * u * u * p.y() + 3 * u * u * t * y1 + 3 * u * t * t * y2 + t * t * t * y3);
        }
        return *this;
    }

    Builder& close()
    {
        m_contours.back().closed = true;
        return *this;
    }

    //! In parts of the size
    Builder& polygon(const std::vector<PointF>& relative)
    {
        ShapeContour contour;
        for (const PointF& p : relative) {
            contour.points.emplace_back(p.x() * w, p.y() * h);
        }
        m_contours.push_back(contour);
        return *this;
    }

    Builder& ellipse(double cx, double cy, double rx, double ry)
    {
        m_contours.push_back({ {}, false });
        return arc(cx, cy, rx, ry, 0.0, 360.0).close();
    }

    //! Stretched to the whole rectangle
    Builder& star(int tips, double inner, double startAngle = -90.0)
    {
        std::vector<PointF> p;
        for (int i = 0; i < tips * 2; ++i) {
            const double r = i % 2 ? inner : 1.0;
            const double a = (startAngle + 180.0 * i / tips) * RAD;
            p.emplace_back(r * std::cos(a), r * std::sin(a));
        }
        return stretched(p);
    }

    Builder& regular(int sides, double startAngle)
    {
        std::vector<PointF> p;
        for (int i = 0; i < sides; ++i) {
            const double a = (startAngle + 360.0 * i / sides) * RAD;
            p.emplace_back(std::cos(a), std::sin(a));
        }
        return stretched(p);
    }

    Builder& roundRect(double x, double y, double width, double height, double r)
    {
        m_contours.push_back({ {}, false });
        arc(x + width - r, y + r, r, r, -90, 0).arc(x + width - r, y + height - r, r, r, 0, 90);
        return arc(x + r, y + height - r, r, r, 90, 180).arc(x + r, y + r, r, r, 180, 270).close();
    }

    std::vector<ShapeContour> result() const { return m_contours; }

private:
    std::vector<PointF>& points() { return m_contours.back().points; }

    Builder& stretched(const std::vector<PointF>& p)
    {
        double left = 1.0, right = -1.0, top = 1.0, bottom = -1.0;
        for (const PointF& q : p) {
            left = std::min(left, q.x());
            right = std::max(right, q.x());
            top = std::min(top, q.y());
            bottom = std::max(bottom, q.y());
        }
        std::vector<PointF> relative;
        for (const PointF& q : p) {
            relative.emplace_back((q.x() - left) / (right - left), (q.y() - top) / (bottom - top));
        }
        return polygon(relative);
    }

    std::vector<ShapeContour> m_contours;
};

using Draw = std::function<void (Builder&)>;

struct ShapeDefinition {
    ShapeName name;
    Draw draw;
};

void addCloud(Builder& b, double height)
{
    const double w = b.w;
    const double h = height;
    b.move(0.16 * w, 0.88 * h);
    b.cubic(-0.03 * w, 0.90 * h, -0.05 * w, 0.52 * h, 0.10 * w, 0.48 * h);
    b.cubic(0.02 * w, 0.20 * h, 0.22 * w, 0.06 * h, 0.35 * w, 0.18 * h);
    b.cubic(0.42 * w, -0.06 * h, 0.68 * w, -0.05 * h, 0.73 * w, 0.16 * h);
    b.cubic(0.90 * w, 0.08 * h, 1.00 * w, 0.30 * h, 0.92 * w, 0.44 * h);
    b.cubic(1.05 * w, 0.58 * h, 1.00 * w, 0.88 * h, 0.82 * w, 0.86 * h);
    b.cubic(0.75 * w, 1.03 * h, 0.56 * w, 1.04 * h, 0.50 * w, 0.90 * h);
    b.cubic(0.42 * w, 1.04 * h, 0.22 * w, 1.03 * h, 0.16 * w, 0.88 * h).close();
}

const std::vector<ShapeDefinition>& definitions()
{
    static const std::vector<ShapeDefinition> all {
        { { u"rectangle", "basic" }, [](Builder& b) { b.polygon({ { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } }); } },
        { { u"roundRect", "basic" }, [](Builder& b) { b.roundRect(0, 0, b.w, b.h, b.m * 0.18); } },
        { { u"pill", "basic" }, [](Builder& b) { b.roundRect(0, 0, b.w, b.h, b.m * 0.5); } },
        { { u"snipRect", "basic" }, [](Builder& b) {
            const double c = b.m * 0.2;
            b.move(0, 0).line(b.w - c, 0).line(b.w, c).line(b.w, b.h).line(c, b.h).line(0, b.h - c).close();
        } },
        { { u"octagonRect", "basic" }, [](Builder& b) {
            const double c = b.m * 0.2;
            b.move(c, 0).line(b.w - c, 0).line(b.w, c).line(b.w, b.h - c).line(b.w - c, b.h).line(c, b.h).line(0, b.h - c).line(0, c)
            .close();
        } },
        { { u"plaque", "basic" }, [](Builder& b) {
            const double r = b.m * 0.18;
            b.move(r, 0).line(b.w - r, 0).arc(b.w, 0, r, r, 180, 90).arc(b.w, b.h, r, r, 270, 180);
            b.arc(0, b.h, r, r, 0, -90).arc(0, 0, r, r, 90, 0).close();
        } },
        { { u"ellipse", "basic" }, [](Builder& b) { b.ellipse(b.w / 2, b.h / 2, b.w / 2, b.h / 2); } },
        { { u"triangle", "basic" }, [](Builder& b) { b.polygon({ { 0.5, 0 }, { 1, 1 }, { 0, 1 } }); } },
        { { u"rightTriangle", "basic" }, [](Builder& b) { b.polygon({ { 0, 0 }, { 1, 1 }, { 0, 1 } }); } },
        { { u"parallelogram", "basic" }, [](Builder& b) { b.polygon({ { 0.25, 0 }, { 1, 0 }, { 0.75, 1 }, { 0, 1 } }); } },
        { { u"trapezoid", "basic" }, [](Builder& b) { b.polygon({ { 0.22, 0 }, { 0.78, 0 }, { 1, 1 }, { 0, 1 } }); } },
        { { u"diamond", "basic" }, [](Builder& b) { b.polygon({ { 0.5, 0 }, { 1, 0.5 }, { 0.5, 1 }, { 0, 0.5 } }); } },
        { { u"pentagon", "basic" }, [](Builder& b) { b.regular(5, -90); } },
        { { u"hexagon", "basic" }, [](Builder& b) { b.regular(6, 0); } },
        { { u"heptagon", "basic" }, [](Builder& b) { b.regular(7, -90); } },
        { { u"octagon", "basic" }, [](Builder& b) { b.regular(8, 22.5); } },
        { { u"dodecagon", "basic" }, [](Builder& b) { b.regular(12, 15); } },
        { { u"halfCircle", "basic" }, [](Builder& b) { b.arc(b.w / 2, b.h, b.w / 2, b.h, 180, 360).close(); } },
        { { u"quarterCircle", "basic" }, [](Builder& b) { b.move(0, b.h).arc(0, b.h, b.w, b.h, -90, 0).close(); } },
        { { u"pie", "basic" }, [](Builder& b) {
            b.move(b.w / 2, b.h / 2).arc(b.w / 2, b.h / 2, b.w / 2, b.h / 2, 0, 270).close();
        } },
        { { u"teardrop", "basic" }, [](Builder& b) {
            b.move(b.w, 0).line(b.w, b.h / 2).arc(b.w / 2, b.h / 2, b.w / 2, b.h / 2, 0, 270).close();
        } },
        { { u"ring", "basic" }, [](Builder& b) {
            const double t = b.m * 0.2;
            b.ellipse(b.w / 2, b.h / 2, b.w / 2, b.h / 2).ellipse(b.w / 2, b.h / 2, b.w / 2 - t, b.h / 2 - t);
        } },
        { { u"frame", "basic" }, [](Builder& b) {
            const double t = b.m * 0.15;
            b.polygon({ { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } });
            b.move(t, t).line(b.w - t, t).line(b.w - t, b.h - t).line(t, b.h - t).close();
        } },
        { { u"lShape", "basic" }, [](Builder& b) {
            const double t = b.m * 0.4;
            b.move(0, 0).line(t, 0).line(t, b.h - t).line(b.w, b.h - t).line(b.w, b.h).line(0, b.h).close();
        } },
        { { u"cross", "basic" }, [](Builder& b) {
            const double t = b.m * 0.3;
            b.move(t, 0).line(b.w - t, 0).line(b.w - t, t).line(b.w, t).line(b.w, b.h - t).line(b.w - t, b.h - t).line(b.w - t, b.h);
            b.line(t, b.h).line(t, b.h - t).line(0, b.h - t).line(0, t).line(t, t).close();
        } },
        { { u"cube", "basic" }, [](Builder& b) {
            const double d = b.m * 0.25;
            b.move(0, d).line(d, 0).line(b.w, 0).line(b.w, b.h - d).line(b.w - d, b.h).line(0, b.h).close();
            b.move(0, d).line(b.w - d, d).line(b.w - d, b.h);
            b.move(b.w - d, d).line(b.w, 0);
        } },
        { { u"cylinder", "basic" }, [](Builder& b) {
            const double r = std::min(b.h * 0.15, b.w * 0.25);
            b.move(0, r).arc(b.w / 2, r, b.w / 2, r, 180, 360).line(b.w, b.h - r).arc(b.w / 2, b.h - r, b.w / 2, r, 0, 180).close();
            b.move(b.w, r).arc(b.w / 2, r, b.w / 2, r, 0, 180);
        } },
        { { u"heart", "basic" }, [](Builder& b) {
            const double w = b.w;
            const double h = b.h;
            b.move(w / 2, h);
            b.cubic(0.40 * w, 0.85 * h, 0, 0.62 * h, 0, 0.30 * h).cubic(0, 0.02 * h, 0.38 * w, -0.12 * h, w / 2, 0.22 * h);
            b.cubic(0.62 * w, -0.12 * h, w, 0.02 * h, w, 0.30 * h).cubic(w, 0.62 * h, 0.60 * w, 0.85 * h, w / 2, h).close();
        } },
        { { u"lightning", "basic" }, [](Builder& b) {
            b.polygon({ { 0.40, 0 }, { 0.60, 0.29 }, { 0.52, 0.32 }, { 0.77, 0.56 }, { 0.68, 0.59 }, { 1, 1 }, { 0.46, 0.68 },
                          { 0.57, 0.64 }, { 0.23, 0.45 }, { 0.36, 0.39 }, { 0, 0.18 } });
        } },
        { { u"sun", "basic" }, [](Builder& b) {
            b.ellipse(b.w / 2, b.h / 2, b.w * 0.27, b.h * 0.27);
            for (int i = 0; i < 8; ++i) {
                auto at = [&b](double angle, double r) {
                    return PointF(0.5 + r * std::cos(angle * RAD), 0.5 + r * std::sin(angle * RAD));
                };
                const double a = 45.0 * i;
                b.polygon({ at(a, 0.5), at(a + 13.0, 0.34), at(a - 13.0, 0.34) });
            }
        } },
        { { u"moon", "basic" }, [](Builder& b) {
            b.move(b.w, 0).cubic(-0.33 * b.w, 0.02 * b.h, -0.33 * b.w, 0.98 * b.h, b.w, b.h);
            b.cubic(0.35 * b.w, 0.80 * b.h, 0.35 * b.w, 0.20 * b.h, b.w, 0).close();
        } },
        { { u"cloud", "basic" }, [](Builder& b) { addCloud(b, b.h); } },

        { { u"arrowRight", "arrows" }, [](Builder& b) {
            const double d = std::min(b.h * 0.5, b.w);
            b.move(0, b.h * 0.25).line(b.w - d, b.h * 0.25).line(b.w - d, 0).line(b.w, b.h / 2).line(b.w - d, b.h);
            b.line(b.w - d, b.h * 0.75).line(0, b.h * 0.75).close();
        } },
        { { u"arrowLeft", "arrows" }, [](Builder& b) {
            const double d = std::min(b.h * 0.5, b.w);
            b.move(b.w, b.h * 0.25).line(d, b.h * 0.25).line(d, 0).line(0, b.h / 2).line(d, b.h).line(d, b.h * 0.75);
            b.line(b.w, b.h * 0.75).close();
        } },
        { { u"arrowUp", "arrows" }, [](Builder& b) {
            const double d = std::min(b.w * 0.5, b.h);
            b.move(b.w * 0.25, b.h).line(b.w * 0.25, d).line(0, d).line(b.w / 2, 0).line(b.w, d).line(b.w * 0.75, d);
            b.line(b.w * 0.75, b.h).close();
        } },
        { { u"arrowDown", "arrows" }, [](Builder& b) {
            const double d = std::min(b.w * 0.5, b.h);
            b.move(b.w * 0.25, 0).line(b.w * 0.25, b.h - d).line(0, b.h - d).line(b.w / 2, b.h).line(b.w, b.h - d);
            b.line(b.w * 0.75, b.h - d).line(b.w * 0.75, 0).close();
        } },
        { { u"arrowLeftRight", "arrows" }, [](Builder& b) {
            const double d = std::min(b.h * 0.5, b.w * 0.5);
            b.move(0, b.h / 2).line(d, 0).line(d, b.h * 0.25).line(b.w - d, b.h * 0.25).line(b.w - d, 0).line(b.w, b.h / 2);
            b.line(b.w - d, b.h).line(b.w - d, b.h * 0.75).line(d, b.h * 0.75).line(d, b.h).close();
        } },
        { { u"arrowUpDown", "arrows" }, [](Builder& b) {
            const double d = std::min(b.w * 0.5, b.h * 0.5);
            b.move(b.w / 2, 0).line(b.w, d).line(b.w * 0.75, d).line(b.w * 0.75, b.h - d).line(b.w, b.h - d).line(b.w / 2, b.h);
            b.line(0, b.h - d).line(b.w * 0.25, b.h - d).line(b.w * 0.25, d).line(0, d).close();
        } },
        { { u"arrowQuad", "arrows" }, [](Builder& b) {
            std::vector<PointF> p;
            const std::vector<PointF> quarter { { 0.5, 0 }, { 0.66, 0.2 }, { 0.57, 0.2 }, { 0.57, 0.43 }, { 0.8, 0.43 }, { 0.8, 0.34 } };
            for (int i = 0; i < 4; ++i) {
                for (PointF q : quarter) {
                    for (int k = 0; k < i; ++k) {
                        q = PointF(1.0 - q.y(), q.x());
                    }
                    p.push_back(q);
                }
            }
            b.polygon(p);
        } },
        { { u"arrowBent", "arrows" }, [](Builder& b) {
            const double t = b.m * 0.25;
            const double d = b.m * 0.35;
            const double y = d; // the middle of the arrow
            b.move(0, b.h).line(0, y + t * 1.5).arc(t * 2, y + t * 1.5, t * 2, t * 2, 180, 270).line(b.w - d, y - t / 2);
            b.line(b.w - d, 0).line(b.w, y).line(b.w - d, y * 2).line(b.w - d, y + t / 2).line(t * 2, y + t / 2);
            b.arc(t * 2, y + t * 1.5, t, t, 270, 180).line(t, b.h).close();
        } },
        { { u"arrowUturn", "arrows" }, [](Builder& b) {
            const double t = b.w * 0.2;
            const double head = b.w * 0.5;
            const double r = (b.w - head / 2 + t / 2) / 2;
            const double ry = std::min(r, b.h * 0.5);
            const double k = std::max(ry - t, 0.1 * ry);
            const double tip = b.h * 0.8;
            const double y = std::max(tip - head * 0.6, ry);
            const double right = 2 * r;
            b.move(0, b.h).arc(r, ry, r, ry, 180, 360).line(right, y).line(b.w, y).line(right - t / 2, tip).line(b.w - head, y);
            b.line(right - t, y).arc(r, ry, r - t, k, 360, 180).line(t, b.h).close();
        } },
        { { u"chevron", "arrows" }, [](Builder& b) {
            const double d = std::min(b.h * 0.5, b.w * 0.5);
            b.move(0, 0).line(b.w - d, 0).line(b.w, b.h / 2).line(b.w - d, b.h).line(0, b.h).line(d, b.h / 2).close();
        } },
        { { u"homePlate", "arrows" }, [](Builder& b) {
            const double d = std::min(b.h * 0.5, b.w * 0.5);
            b.move(0, 0).line(b.w - d, 0).line(b.w, b.h / 2).line(b.w - d, b.h).line(0, b.h).close();
        } },
        { { u"arrowNotched", "arrows" }, [](Builder& b) {
            const double d = std::min(b.h * 0.5, b.w);
            b.move(0, b.h * 0.25).line(b.w - d, b.h * 0.25).line(b.w - d, 0).line(b.w, b.h / 2).line(b.w - d, b.h);
            b.line(b.w - d, b.h * 0.75).line(0, b.h * 0.75).line(d * 0.5, b.h / 2).close();
        } },

        { { u"star4", "stars" }, [](Builder& b) { b.star(4, 0.38); } },
        { { u"star5", "stars" }, [](Builder& b) { b.star(5, 0.382); } },
        { { u"star6", "stars" }, [](Builder& b) { b.star(6, 0.577); } },
        { { u"star8", "stars" }, [](Builder& b) { b.star(8, 0.72); } },
        { { u"star12", "stars" }, [](Builder& b) { b.star(12, 0.75); } },
        { { u"star24", "stars" }, [](Builder& b) { b.star(24, 0.8); } },
        { { u"explosion", "stars" }, [](Builder& b) {
            b.polygon({ { 0.50, 0.27 }, { 0.67, 0.00 }, { 0.65, 0.25 }, { 0.86, 0.20 }, { 0.78, 0.37 }, { 1.00, 0.42 }, { 0.83, 0.56 },
                          { 0.98, 0.72 }, { 0.75, 0.69 }, { 0.77, 0.90 }, { 0.61, 0.74 }, { 0.52, 1.00 }, { 0.43, 0.77 }, { 0.27, 0.92 },
                          { 0.29, 0.70 }, { 0.05, 0.76 }, { 0.20, 0.58 }, { 0.00, 0.45 }, { 0.22, 0.38 }, { 0.08, 0.12 },
                          { 0.36, 0.27 }, { 0.40, 0.09 } });
        } },
        { { u"ribbon", "stars" }, [](Builder& b) {
            b.polygon({ { 0.2, 0 }, { 0.8, 0 }, { 0.8, 0.2 }, { 1, 0.2 }, { 0.9, 0.6 }, { 1, 1 }, { 0.7, 1 }, { 0.7, 0.8 }, { 0.3, 0.8 },
                          { 0.3, 1 }, { 0, 1 }, { 0.1, 0.6 }, { 0, 0.2 }, { 0.2, 0.2 } });
            b.move(0.2 * b.w, 0.2 * b.h).line(0.2 * b.w, 0.8 * b.h).line(0.3 * b.w, 0.8 * b.h);
            b.move(0.8 * b.w, 0.2 * b.h).line(0.8 * b.w, 0.8 * b.h).line(0.7 * b.w, 0.8 * b.h);
        } },
        { { u"wave", "stars" }, [](Builder& b) {
            const double w = b.w;
            const double h = b.h;
            b.move(0, 0.12 * h).cubic(0.33 * w, -0.28 * h, 0.67 * w, 0.52 * h, w, 0.12 * h).line(w, 0.88 * h);
            b.cubic(0.67 * w, 1.28 * h, 0.33 * w, 0.48 * h, 0, 0.88 * h).close();
        } },

        { { u"calloutRect", "callouts" }, [](Builder& b) {
            b.polygon({ { 0, 0 }, { 1, 0 }, { 1, 0.75 }, { 0.42, 0.75 }, { 0.2, 1 }, { 0.18, 0.75 }, { 0, 0.75 } });
        } },
        { { u"calloutRound", "callouts" }, [](Builder& b) {
            const double h = b.h * 0.75;
            const double r = std::min(b.w, h) * 0.18;
            b.arc(b.w - r, r, r, r, -90, 0).arc(b.w - r, h - r, r, r, 0, 90).line(b.w * 0.42, h).line(b.w * 0.2, b.h);
            b.line(b.w * 0.22, h).arc(r, h - r, r, r, 90, 180).arc(r, r, r, r, 180, 270).close();
        } },
        { { u"calloutEllipse", "callouts" }, [](Builder& b) {
            b.arc(b.w / 2, b.h * 0.4, b.w / 2, b.h * 0.4, 135, -205).line(b.w * 0.12, b.h).close();
        } },
        { { u"calloutCloud", "callouts" }, [](Builder& b) {
            addCloud(b, b.h * 0.78);
            b.ellipse(b.w * 0.25, b.h * 0.85, b.w * 0.05, b.h * 0.045).ellipse(b.w * 0.15, b.h * 0.95, b.w * 0.03, b.h * 0.03);
        } },

        { { u"braceLeft", "signs" }, [](Builder& b) {
            const double r = std::min(b.w / 2, b.h / 4);
            const double x = b.w / 2;
            b.move(b.w, 0).arc(x + (b.w - x), r, b.w - x, r, 270, 180).line(x, b.h / 2 - r).arc(0, b.h / 2 - r, x, r, 0, 90);
            b.arc(0, b.h / 2 + r, x, r, 270, 360).line(x, b.h - r).arc(b.w, b.h - r, b.w - x, r, 180, 90);
        } },
        { { u"braceRight", "signs" }, [](Builder& b) {
            const double r = std::min(b.w / 2, b.h / 4);
            const double x = b.w / 2;
            b.move(0, 0).arc(0, r, x, r, 270, 360).line(x, b.h / 2 - r).arc(b.w, b.h / 2 - r, b.w - x, r, 180, 90);
            b.arc(b.w, b.h / 2 + r, b.w - x, r, 270, 180).line(x, b.h - r).arc(0, b.h - r, x, r, 0, 90);
        } },
        { { u"bracketLeft", "signs" }, [](Builder& b) { b.move(b.w, 0).line(0, 0).line(0, b.h).line(b.w, b.h); } },
        { { u"bracketRight", "signs" }, [](Builder& b) { b.move(0, 0).line(b.w, 0).line(b.w, b.h).line(0, b.h); } },
        { { u"parenLeft", "signs" }, [](Builder& b) { b.arc(b.w, b.h / 2, b.w, b.h / 2, 270, 90); } },
        { { u"parenRight", "signs" }, [](Builder& b) { b.arc(0, b.h / 2, b.w, b.h / 2, -90, 90); } },
        { { u"bracketTop", "signs" }, [](Builder& b) { b.move(0, b.h).line(0, 0).line(b.w, 0).line(b.w, b.h); } },
        { { u"bracketBottom", "signs" }, [](Builder& b) { b.move(0, 0).line(0, b.h).line(b.w, b.h).line(b.w, 0); } },
        { { u"arcTop", "signs" }, [](Builder& b) { b.arc(b.w / 2, b.h, b.w / 2, b.h, 180, 360); } },
        { { u"arcBottom", "signs" }, [](Builder& b) { b.arc(b.w / 2, 0, b.w / 2, b.h, 180, 0); } },
        { { u"hairpinOpen", "signs" }, [](Builder& b) { b.move(b.w, 0).line(0, b.h / 2).line(b.w, b.h); } },
        { { u"hairpinClose", "signs" }, [](Builder& b) { b.move(0, 0).line(b.w, b.h / 2).line(0, b.h); } },
        { { u"waveLine", "signs" }, [](Builder& b) {
            const int steps = 160;
            const double waves = std::max(2.0, std::round(b.w / std::max(b.h * 2.0, 0.1)));
            for (int i = 0; i <= steps * std::min(int(waves), 40) / 4; ++i) {
                const double t = double(i) / (steps * std::min(int(waves), 40) / 4);
                const PointF p(b.w * t, b.h / 2 * (1.0 - std::sin(t * std::min(waves, 40.0) * 2.0 * M_PI)));
                i == 0 ? b.move(p.x(), p.y()) : b.line(p.x(), p.y());
            }
        } },
        { { u"zigzag", "signs" }, [](Builder& b) {
            const int teeth = std::clamp(int(std::round(b.w / std::max(b.h, 0.1))), 3, 80);
            b.move(0, b.h);
            for (int i = 1; i <= teeth; ++i) {
                b.line(b.w * i / teeth, i % 2 ? 0.0 : b.h);
            }
        } },
        { { u"spiral", "signs" }, [](Builder& b) {
            const int steps = 240;
            for (int i = 0; i <= steps; ++i) {
                const double t = double(i) / steps;
                const double a = t * 3.0 * 2.0 * M_PI;
                const PointF p(b.w / 2 * (1.0 + t * std::cos(a)), b.h / 2 * (1.0 + t * std::sin(a)));
                i == 0 ? b.move(p.x(), p.y()) : b.line(p.x(), p.y());
            }
        } },
        { { u"crossed", "signs" }, [](Builder& b) { b.move(0, 0).line(b.w, b.h).move(b.w, 0).line(0, b.h); } },
        { { u"noSign", "signs" }, [](Builder& b) {
            const double k = std::sqrt(0.5) / 2.0;
            b.ellipse(b.w / 2, b.h / 2, b.w / 2, b.h / 2);
            b.move(b.w * (0.5 - k), b.h * (0.5 - k)).line(b.w * (0.5 + k), b.h * (0.5 + k));
        } },
    };
    return all;
}
}

const std::vector<ShapeName>& mu::engraving::rendering::score::pageObjectShapeNames()
{
    static const std::vector<ShapeName> names = [] {
        std::vector<ShapeName> result;
        for (const ShapeDefinition& d : definitions()) {
            result.push_back(d.name);
        }
        return result;
    }();
    return names;
}

std::vector<ShapeContour> mu::engraving::rendering::score::shapeContours(const String& shape, double width, double height)
{
    const std::vector<ShapeDefinition>& all = definitions();
    auto it = std::find_if(all.begin(), all.end(), [&shape](const ShapeDefinition& d) { return shape == d.name.id; });
    if (it == all.end()) { // from a newer version
        it = all.begin();
    }
    Builder builder(std::max(width, 0.001), std::max(height, 0.001));
    it->draw(builder);
    return builder.result();
}

std::vector<PointF> mu::engraving::rendering::score::linePoints(const String& shape, const PointF& end)
{
    if (shape == u"elbow") {
        const double x = end.x() / 2.0;
        return { PointF(), PointF(x, 0.0), PointF(x, end.y()), end };
    }
    if (shape == u"curve") {
        std::vector<PointF> points;
        static constexpr int STEPS = 32;
        for (int i = 0; i <= STEPS; ++i) {
            const double t = double(i) / STEPS;
            const double u = 1.0 - t;
            // Control points in the middle: it leaves and arrives horizontally
            points.emplace_back(end.x() * (1.5 * u * u * t + 1.5 * u * t * t + t * t * t), end.y() * (3.0 * u * t * t + t * t * t));
        }
        return points;
    }
    return { PointF(), end };
}
