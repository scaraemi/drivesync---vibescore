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


#include "pageobjectsrw.h"

#include <array>

#include "../dom/pageobject.h"
#include "../dom/score.h"

#include "xmlreader.h"
#include "xmlwriter.h"

using namespace mu::engraving;

static const std::array<const char*, 6> TYPE_NAMES { "text", "rectangle", "ellipse", "line", "arrow", "pen" };

void mu::engraving::writePageObjects(const Score* score, XmlWriter& xml)
{
    if (score->pageObjects().empty()) {
        return;
    }

    xml.startElement("PageObjects");
    for (const PageObject& o : score->pageObjects()) {
        xml.startElement("PageObject", { { "type", TYPE_NAMES.at(size_t(o.type)) }, { "page", o.page } });
        xml.tag("rect", { { "x", o.rect.x() }, { "y", o.rect.y() }, { "w", o.rect.width() }, { "h", o.rect.height() } });
        xml.tag("color", { { "r", o.color.red() }, { "g", o.color.green() }, { "b", o.color.blue() }, { "a", o.color.alpha() } });
        if (o.fill.alpha() > 0) {
            xml.tag("fill", { { "r", o.fill.red() }, { "g", o.fill.green() }, { "b", o.fill.blue() }, { "a", o.fill.alpha() } });
        }
        xml.tag("lineWidth", o.lineWidth);
        if (o.behind) {
            xml.tag("behind", 1);
        }
        if (o.type == PageObject::Type::Text) {
            xml.tag("fontSize", o.fontSize);
            xml.tag("bold", int(o.bold));
            xml.tag("italic", int(o.italic));
            // One element for each line: line breaks in a text would not be kept
            for (const String& line : o.text.split(u'\n')) {
                xml.tag("text", line);
            }
        }
        for (const PointF& p : o.points) {
            xml.tag("point", { { "x", p.x() }, { "y", p.y() } });
        }
        xml.endElement();
    }
    xml.endElement();
}

void mu::engraving::readPageObjects(Score* score, XmlReader& xml)
{
    std::vector<PageObject> objects;

    while (xml.readNextStartElement()) {
        if (xml.name() != "PageObject") {
            xml.unknown();
            continue;
        }

        PageObject o;
        bool known = false;
        const muse::AsciiStringView type = xml.asciiAttribute("type");
        for (size_t i = 0; i < TYPE_NAMES.size(); ++i) {
            if (type == TYPE_NAMES.at(i)) {
                o.type = PageObject::Type(i);
                known = true;
            }
        }
        o.page = std::max(xml.intAttribute("page", 0), 0);

        bool hasText = false;
        while (xml.readNextStartElement()) {
            const muse::AsciiStringView tag(xml.name());
            if (tag == "rect") {
                o.rect = xml.readRect();
            } else if (tag == "color") {
                o.color = xml.readColor();
            } else if (tag == "fill") {
                o.fill = xml.readColor();
            } else if (tag == "lineWidth") {
                o.lineWidth = xml.readDouble();
            } else if (tag == "behind") {
                o.behind = xml.readBool();
            } else if (tag == "fontSize") {
                o.fontSize = xml.readDouble();
            } else if (tag == "bold") {
                o.bold = xml.readBool();
            } else if (tag == "italic") {
                o.italic = xml.readBool();
            } else if (tag == "text") {
                o.text += (hasText ? String(u"\n") : String()) + xml.readText();
                hasText = true;
            } else if (tag == "point") {
                o.points.push_back(xml.readPoint());
            } else {
                xml.unknown();
            }
        }

        if (known) {
            objects.push_back(o);
        }
    }

    score->setPageObjects(objects);
}
