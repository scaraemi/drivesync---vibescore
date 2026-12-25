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

#include <algorithm>
#include <array>

#include "xmlreader.h"
#include "xmlwriter.h"

using namespace mu::engraving;

static const std::array<const char*, 6> TYPE_NAMES { "text", "shape", "line", "pen", "image", "background" };

static const char* BASE64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static String toBase64(const muse::ByteArray& data)
{
    std::string result;
    result.reserve((data.size() + 2) / 3 * 4);
    for (size_t i = 0; i < data.size(); i += 3) {
        const size_t count = std::min<size_t>(data.size() - i, 3);
        uint32_t bits = uint32_t(data.at(i)) << 16;
        bits |= count > 1 ? uint32_t(data.at(i + 1)) << 8 : 0;
        bits |= count > 2 ? uint32_t(data.at(i + 2)) : 0;
        result += BASE64[(bits >> 18) & 63];
        result += BASE64[(bits >> 12) & 63];
        result += count > 1 ? BASE64[(bits >> 6) & 63] : '=';
        result += count > 2 ? BASE64[bits & 63] : '=';
    }
    return String::fromAscii(result.c_str());
}

static muse::ByteArray fromBase64(const String& text)
{
    std::array<int, 128> values;
    values.fill(-1);
    for (int i = 0; i < 64; ++i) {
        values[size_t(BASE64[i])] = i;
    }

    std::vector<uint8_t> result;
    result.reserve(text.size() / 4 * 3);
    uint32_t bits = 0;
    int count = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        const char16_t c = text.at(i).unicode();
        const int value = c < 128 ? values[c] : -1;
        if (value < 0) {
            continue;
        }
        bits = (bits << 6) | uint32_t(value);
        count += 6;
        if (count >= 8) {
            count -= 8;
            result.push_back(uint8_t((bits >> count) & 0xFF));
        }
    }
    return muse::ByteArray(result.data(), result.size());
}

static void writeColor(XmlWriter& xml, const char* tag, const Color& c)
{
    xml.tag(tag, { { "r", c.red() }, { "g", c.green() }, { "b", c.blue() }, { "a", c.alpha() } });
}

static void writeText(const PageText& text, XmlWriter& xml)
{
    if (text.paragraphs.empty()) {
        return;
    }
    xml.startElement("PageText", { { "verticalAlign", text.verticalAlign } });
    for (const PageText::Paragraph& p : text.paragraphs) {
        xml.startElement("paragraph", { { "align", p.align } });
        for (const PageText::Run& r : p.runs) {
            xml.startElement("run", { { "font", r.font }, { "size", r.size }, { "bold", int(r.bold) }, { "italic", int(r.italic) },
                                 { "underline", int(r.underline) }, { "strike", int(r.strike) } });
            writeColor(xml, "color", r.color);
            xml.tag("text", r.text);
            xml.endElement();
        }
        xml.endElement();
    }
    xml.endElement();
}

static PageText readText(XmlReader& xml)
{
    PageText text;
    text.verticalAlign = xml.intAttribute("verticalAlign", 0);
    while (xml.readNextStartElement()) {
        if (xml.name() != "paragraph") {
            xml.unknown();
            continue;
        }
        PageText::Paragraph paragraph;
        paragraph.align = xml.intAttribute("align", 0);
        while (xml.readNextStartElement()) {
            if (xml.name() != "run") {
                xml.unknown();
                continue;
            }
            PageText::Run run;
            run.font = xml.attribute("font", run.font);
            run.size = xml.doubleAttribute("size", run.size);
            run.bold = xml.intAttribute("bold", 0);
            run.italic = xml.intAttribute("italic", 0);
            run.underline = xml.intAttribute("underline", 0);
            run.strike = xml.intAttribute("strike", 0);
            while (xml.readNextStartElement()) {
                if (xml.name() == "color") {
                    run.color = xml.readColor();
                } else if (xml.name() == "text") {
                    run.text = xml.readText();
                } else {
                    xml.unknown();
                }
            }
            paragraph.runs.push_back(run);
        }
        if (paragraph.runs.empty()) {
            paragraph.runs.push_back({});
        }
        text.paragraphs.push_back(paragraph);
    }
    return text;
}

void mu::engraving::writePageObjects(const std::vector<PageObject>& objects, XmlWriter& xml)
{
    if (objects.empty()) {
        return;
    }

    xml.startElement("PageObjects");
    for (const PageObject& o : objects) {
        xml.startElement("PageObject", { { "type", TYPE_NAMES.at(size_t(o.type)) }, { "page", o.page } });
        xml.tag("rect", { { "x", o.rect.x() }, { "y", o.rect.y() }, { "w", o.rect.width() }, { "h", o.rect.height() } });
        xml.tag("rotation", o.rotation, 0.0);
        xml.tag("group", o.group, 0);
        if (!o.shape.empty()) {
            xml.tag("shape", o.shape);
        }
        writeColor(xml, "color", o.color);
        if (o.fill.alpha() > 0) {
            writeColor(xml, "fill", o.fill);
        }
        if (o.fillEnd.alpha() > 0) {
            writeColor(xml, "fillEnd", o.fillEnd);
            xml.tag("gradientAngle", o.gradientAngle);
        }
        xml.tag("lineWidth", o.lineWidth);
        xml.tag("dash", o.dash, 0);
        xml.tag("startHead", int(o.startHead), 0);
        xml.tag("endHead", int(o.endHead), 0);
        xml.tag("opacity", o.opacity, 1.0);
        xml.tag("shadow", int(o.shadow), 0);
        xml.tag("behind", int(o.behind), 0);
        writeText(o.text, xml);
        for (const PointF& p : o.points) {
            xml.tag("point", { { "x", p.x() }, { "y", p.y() } });
        }
        if (!o.image.empty()) {
            if (o.crop != RectF(0.0, 0.0, 1.0, 1.0)) {
                xml.tag("crop", { { "x", o.crop.x() }, { "y", o.crop.y() }, { "w", o.crop.width() }, { "h", o.crop.height() } });
            }
            xml.tag("image", toBase64(o.image));
        }
        xml.endElement();
    }
    xml.endElement();
}

std::vector<PageObject> mu::engraving::readPageObjects(XmlReader& xml)
{
    std::vector<PageObject> objects;

    while (xml.readNextStartElement()) {
        if (xml.name() != "PageObject") {
            xml.unknown();
            continue;
        }

        PageObject o;
        bool known = true;
        const muse::AsciiStringView type = xml.asciiAttribute("type");
        const auto it = std::find_if(TYPE_NAMES.begin(), TYPE_NAMES.end(), [&type](const char* name) { return type == name; });
        if (it != TYPE_NAMES.end()) {
            o.type = PageObject::Type(it - TYPE_NAMES.begin());
        } else if (type == "rectangle" || type == "ellipse") { // the first version of these objects
            o.type = PageObject::Type::Shape;
            o.shape = type == "ellipse" ? u"ellipse" : u"rectangle";
        } else if (type == "arrow") {
            o.type = PageObject::Type::Line;
            o.endHead = PageObject::ArrowHead::Triangle;
        } else {
            known = false;
        }
        o.page = std::max(xml.intAttribute("page", 0), PageObject::EVERY_PAGE);

        // The text of the first version: one style, one element for each line
        PageText::Run oldStyle;
        std::vector<String> oldLines;

        while (xml.readNextStartElement()) {
            const muse::AsciiStringView tag(xml.name());
            if (tag == "rect") {
                o.rect = xml.readRect();
            } else if (tag == "rotation") {
                o.rotation = xml.readDouble();
            } else if (tag == "group") {
                o.group = xml.readInt();
            } else if (tag == "shape") {
                o.shape = xml.readText();
            } else if (tag == "color") {
                o.color = xml.readColor();
            } else if (tag == "fill") {
                o.fill = xml.readColor();
            } else if (tag == "fillEnd") {
                o.fillEnd = xml.readColor();
            } else if (tag == "gradientAngle") {
                o.gradientAngle = xml.readDouble();
            } else if (tag == "lineWidth") {
                o.lineWidth = xml.readDouble();
            } else if (tag == "dash") {
                o.dash = xml.readInt();
            } else if (tag == "startHead") {
                o.startHead = PageObject::ArrowHead(std::clamp(xml.readInt(), 0, int(PageObject::ArrowHead::Bar)));
            } else if (tag == "endHead") {
                o.endHead = PageObject::ArrowHead(std::clamp(xml.readInt(), 0, int(PageObject::ArrowHead::Bar)));
            } else if (tag == "opacity") {
                o.opacity = xml.readDouble();
            } else if (tag == "shadow") {
                o.shadow = xml.readBool();
            } else if (tag == "behind") {
                o.behind = xml.readBool();
            } else if (tag == "PageText") {
                o.text = readText(xml);
            } else if (tag == "point") {
                o.points.push_back(xml.readPoint());
            } else if (tag == "crop") {
                const RectF crop = xml.readRect();
                if (crop.width() > 0.0 && crop.height() > 0.0) {
                    o.crop = crop;
                }
            } else if (tag == "image") {
                o.image = fromBase64(xml.readText());
            } else if (tag == "fontSize") {
                oldStyle.size = xml.readDouble();
            } else if (tag == "bold") {
                oldStyle.bold = xml.readBool();
            } else if (tag == "italic") {
                oldStyle.italic = xml.readBool();
            } else if (tag == "text") {
                oldLines.push_back(xml.readText());
            } else {
                xml.unknown();
            }
        }

        for (const String& line : oldLines) {
            PageText::Run run = oldStyle;
            run.color = o.color;
            run.text = line;
            o.text.paragraphs.push_back({ 0, { run } });
        }

        if (known) {
            objects.push_back(o);
        }
    }

    return objects;
}
