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

#include "pageobjecttext.h"

#include <algorithm>

#include "draw/fontmetrics.h"

using namespace muse::draw;
using namespace mu::engraving;
using namespace mu::engraving::rendering::score;

static const String PAGE_NUMBER(u"‹#›");

Font mu::engraving::rendering::score::fontOf(const PageText::Run& run)
{
    Font font(run.font, Font::Type::Text);
    font.setPointSizeF(run.size);
    font.setBold(run.bold);
    font.setItalic(run.italic);
    font.setUnderline(run.underline);
    font.setStrike(run.strike);
    return font;
}

RectF mu::engraving::rendering::score::textBox(const PageObject& object)
{
    const RectF r(0.0, 0.0, object.rect.width(), object.rect.height());
    if (object.type == PageObject::Type::Text) {
        return r;
    }
    const double margin = std::min(2.0, std::min(r.width(), r.height()) * 0.1);
    return r.adjusted(margin, margin, -margin, -margin);
}

//! Breaks the lines between words, and in a word that is longer than the line
PageTextLayout mu::engraving::rendering::score::layoutPageText(const PageText& text, double width, int pageNumber)
{
    PageTextLayout layout;
    double y = 0.0;

    for (const PageText::Paragraph& paragraph : text.paragraphs) {
        struct Word {
            const PageText::Run* run = nullptr;
            String text;
            double width = 0.0;
            bool space = false;
        };

        std::vector<Word> words;
        for (const PageText::Run& run : paragraph.runs) {
            const FontMetrics metrics(fontOf(run));
            String s = run.text;
            s.replace(PAGE_NUMBER, String::number(pageNumber));
            size_t start = 0;
            while (start < s.size()) {
                const bool space = s.at(start) == u' ';
                size_t end = start + 1;
                while (end < s.size() && (s.at(end) == u' ') == space) {
                    ++end;
                }
                const String part = s.mid(start, end - start);
                words.push_back({ &run, part, metrics.horizontalAdvance(part), space });
                start = end;
            }
        }

        // The pieces of a word that change style in the middle stay together
        std::vector<std::vector<Word> > lines(1);
        double x = 0.0;
        size_t i = 0;
        while (i < words.size()) {
            size_t end = i + 1;
            double wordWidth = words[i].width;
            while (!words[i].space && end < words.size() && !words[end].space) {
                wordWidth += words[end].width;
                ++end;
            }

            if (!words[i].space && x > 0.0 && x + wordWidth > width) {
                lines.push_back({});
                x = 0.0;
            }

            for (; i < end; ++i) {
                Word word = words[i];
                while (!word.space && word.text.size() > 1 && x + word.width > width) {
                    const FontMetrics metrics(fontOf(*word.run));
                    size_t count = word.text.size() - 1;
                    while (count > 1 && x + metrics.horizontalAdvance(word.text.left(count)) > width) {
                        --count;
                    }
                    const String head = word.text.left(count);
                    lines.back().push_back({ word.run, head, metrics.horizontalAdvance(head), false });
                    word.text = word.text.mid(count);
                    word.width = metrics.horizontalAdvance(word.text);
                    lines.push_back({});
                    x = 0.0;
                }
                lines.back().push_back(word);
                x += word.width;
            }
        }

        for (std::vector<Word>& line : lines) {
            while (!line.empty() && line.back().space && line.size() > 1) {
                line.pop_back();
            }

            double ascent = 0.0;
            double lineHeight = 0.0;
            double lineWidth = 0.0;
            auto addRun = [&](const PageText::Run& run) {
                const FontMetrics metrics(fontOf(run));
                ascent = std::max(ascent, metrics.ascent());
                lineHeight = std::max(lineHeight, metrics.lineSpacing());
            };
            for (const Word& word : line) {
                addRun(*word.run);
                lineWidth += word.width;
            }
            if (line.empty() && !paragraph.runs.empty()) {
                addRun(paragraph.runs.front());
            }

            PageTextLine textLine;
            textLine.baseline = y + ascent;
            double pieceX = (width - lineWidth) * 0.5 * paragraph.align;
            for (const Word& word : line) {
                if (!textLine.pieces.empty() && textLine.pieces.back().run == word.run) {
                    textLine.pieces.back().text += word.text;
                } else {
                    textLine.pieces.push_back({ pieceX, word.text, word.run });
                }
                pieceX += word.width;
            }
            layout.lines.push_back(textLine);
            y += lineHeight;
        }
    }

    layout.height = y;
    return layout;
}
