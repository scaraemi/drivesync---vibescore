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

#include <gtest/gtest.h>

#include "engraving/dom/chord.h"
#include "engraving/dom/instrumentname.h"
#include "engraving/dom/masterscore.h"
#include "engraving/dom/note.h"
#include "engraving/dom/part.h"
#include "engraving/dom/measure.h"
#include "engraving/dom/page.h"
#include "engraving/dom/system.h"
#include "engraving/editing/editfreeblocks.h"
#include "engraving/rw/pageobjectsrw.h"
#include "engraving/rw/xmlreader.h"

#include "utils/scorerw.h"

using namespace mu::engraving;

// 16 or more measures of one staff, locked four by four
static const String DATA(u"system_locks_data/system_locks-1.mscx");

class Engraving_FreeBlocksTests : public ::testing::Test
{
public:
    void SetUp() override
    {
        m_score = ScoreRW::readScore(DATA);
        ASSERT_TRUE(m_score);
        ASSERT_GE(m_score->systems().size(), 3u);
    }

    void TearDown() override
    {
        delete m_score;
    }

    template<typename Func>
    void edit(Func f)
    {
        m_score->startCmd(TranslatableString::untranslatable("Free blocks tests"));
        f();
        m_score->endCmd();
    }

    static void expectPlace(const System* s, double x, double y, double width)
    {
        EXPECT_TRUE(s->isFreeBlock());
        EXPECT_NEAR(s->x() / DPMM, x, 0.01);
        EXPECT_NEAR(s->y() / DPMM, y, 0.01);
        EXPECT_NEAR(s->width() / DPMM, width, 0.01);
        const MeasureBase* last = s->last();
        EXPECT_NEAR((last->x() + last->width()) / DPMM, width, 0.5); // the music fills the block
    }

    MasterScore* m_score = nullptr;
};

TEST_F(Engraving_FreeBlocksTests, theOthersStay)
{
    ASSERT_GE(m_score->pages().size(), 2u);

    struct Place {
        page_idx_t page = 0;
        PointF pos;
        double width = 0.0;
    };
    auto places = [this]() {
        std::vector<Place> result;
        for (const System* s : m_score->systems()) {
            result.push_back({ s->page()->pageNumber(), s->pos(), s->width() });
        }
        return result;
    };
    auto compare = [](const std::vector<Place>& a, const std::vector<Place>& b, size_t except) {
        ASSERT_EQ(a.size(), b.size());
        for (size_t i = 0; i < a.size(); ++i) {
            if (i != except) {
                EXPECT_EQ(a.at(i).page, b.at(i).page) << i;
                EXPECT_NEAR(a.at(i).pos.x(), b.at(i).pos.x(), 0.01) << i;
                EXPECT_NEAR(a.at(i).pos.y(), b.at(i).pos.y(), 0.01) << i;
                EXPECT_NEAR(a.at(i).width, b.at(i).width, 0.01) << i;
            }
        }
    };

    const std::vector<Place> before = places();
    const size_t last = before.size() - 1;

    edit([&] { EditFreeBlocks::placeBlock(m_score, m_score->systems().at(1), PointF(90, 200), 70); });
    expectPlace(m_score->systems().at(1), 90, 200, 70);
    compare(before, places(), 1);

    m_score->undoRedo(true, nullptr);
    EXPECT_FALSE(m_score->systems().at(1)->isFreeBlock());
    compare(before, places(), muse::nidx);

    m_score->undoRedo(false, nullptr);
    expectPlace(m_score->systems().at(1), 90, 200, 70);

    // The only system of the last page does not go to the page before
    m_score->undoRedo(true, nullptr);
    edit([&] { EditFreeBlocks::placeBlock(m_score, m_score->systems().at(last), PointF(20, 150), 70); });
    expectPlace(m_score->systems().at(last), 20, 150, 70);
    compare(before, places(), last);

    // Without it the last page is blank
    edit([&] { EditFreeBlocks::removeBlock(m_score, m_score->systems().at(last)); });
    EXPECT_EQ(m_score->pages().size(), before.at(last).page + 1);
    EXPECT_TRUE(EditFreeBlocks::isOffPage(m_score->systems().back()));
    compare(before, places(), last);
}

TEST_F(Engraving_FreeBlocksTests, removeLastOfPage)
{
    const Page* page = m_score->pages().front();
    const System* system = page->systems().back();
    const size_t count = page->systems().size();
    const size_t pages = m_score->pages().size();

    edit([&] { EditFreeBlocks::placeBlock(m_score, system, PointF(20, 150), 70); });
    edit([&] { EditFreeBlocks::removeBlock(m_score, m_score->pages().front()->systems().back()); });

    // The systems of the next page stay there
    EXPECT_EQ(m_score->pages().size(), pages);
    EXPECT_EQ(m_score->pages().front()->systems().size(), count - 1);
}

TEST_F(Engraving_FreeBlocksTests, everySystemIsFree)
{
    edit([&] {
        const std::vector<System*> systems = m_score->systems();
        for (size_t i = 0; i < systems.size(); ++i) {
            EditFreeBlocks::placeBlock(m_score, systems.at(i), PointF(20.0 + 5.0 * i, 250.0 - 20.0 * i), 100);
        }
    });

    for (size_t i = 0; i < m_score->systems().size(); ++i) {
        expectPlace(m_score->systems().at(i), 20.0 + 5.0 * i, 250.0 - 20.0 * i, 100);
    }

    // A change of the music in one block leaves the others where they are
    edit([&] { m_score->systems().at(1)->firstMeasure()->undoChangeProperty(Pid::USER_STRETCH, 2.0); });
    for (size_t i = 0; i < m_score->systems().size(); ++i) {
        expectPlace(m_score->systems().at(i), 20.0 + 5.0 * i, 250.0 - 20.0 * i, 100);
    }
}

TEST_F(Engraving_FreeBlocksTests, searchSideBySide)
{
    const std::vector<System*> systems = m_score->systems();
    edit([&] {
        for (size_t i = 0; i < systems.size(); ++i) {
            EditFreeBlocks::placeBlock(m_score, systems.at(i), PointF(10.0, 100.0 + 30.0 * i), 80);
        }
        EditFreeBlocks::placeBlock(m_score, systems.at(1), PointF(110.0, 100.0), 80);
    });

    const PointF page = m_score->pages().front()->pos();
    auto found = [&](double x, double y) { return m_score->searchSystem(page + PointF(x, y) * DPMM); };

    ASSERT_EQ(found(30, 102).size(), 1u);
    EXPECT_EQ(found(30, 102).front(), m_score->systems().at(0));
    ASSERT_EQ(found(150, 102).size(), 1u);
    EXPECT_EQ(found(150, 102).front(), m_score->systems().at(1));
    EXPECT_TRUE(found(150, 20).empty()); // blank paper
}

TEST_F(Engraving_FreeBlocksTests, saveAndRead)
{
    edit([&] { EditFreeBlocks::placeBlock(m_score, m_score->systems().at(1), PointF(33.5, 120.25), 71.75); });

    const String fileName(u"freeblocks-saved.mscx");
    ASSERT_TRUE(ScoreRW::saveScore(m_score, fileName));
    MasterScore* read = ScoreRW::readScore(fileName, true);
    ASSERT_TRUE(read);
    EXPECT_TRUE(read->systems().at(0)->isFreeBlock()); // see theOthersStay
    EXPECT_EQ(read->pages().size(), m_score->pages().size());
    expectPlace(read->systems().at(1), 33.5, 120.25, 71.75);
    delete read;
}

TEST_F(Engraving_FreeBlocksTests, addAndRemove)
{
    const size_t systemsCount = m_score->systems().size();
    const size_t measuresCount = m_score->nmeasures();

    edit([&] { EditFreeBlocks::addBlock(m_score, m_score->pages().back(), { PointF(40, 230), 60 }, 2); });
    ASSERT_EQ(m_score->systems().size(), systemsCount + 1);
    EXPECT_EQ(m_score->nmeasures(), measuresCount + 2);
    EXPECT_EQ(m_score->systems().back()->measures().size(), 2u);
    expectPlace(m_score->systems().back(), 40, 230, 60);

    edit([&] { EditFreeBlocks::removeBlock(m_score, m_score->systems().back()); });
    EXPECT_EQ(m_score->systems().size(), systemsCount);
    EXPECT_EQ(m_score->nmeasures(), measuresCount);
}

TEST_F(Engraving_FreeBlocksTests, emptyPage)
{
    // Remove everything: a page without any staff
    while (m_score->pages().size() > 1) {
        edit([&] { EditFreeBlocks::removePage(m_score, m_score->pages().back()); });
    }
    while (m_score->systems().size() > 1) {
        edit([&] { EditFreeBlocks::removeBlock(m_score, m_score->systems().back()); });
    }
    edit([&] { EditFreeBlocks::removeBlock(m_score, m_score->systems().back()); });

    ASSERT_EQ(m_score->systems().size(), 1u);
    EXPECT_EQ(m_score->nmeasures(), 1u);
    EXPECT_TRUE(EditFreeBlocks::isOffPage(m_score->systems().front()));

    // The first block uses the measure that was off the page
    edit([&] { EditFreeBlocks::addBlock(m_score, m_score->pages().back(), { PointF(50, 60), 90 }, 3); });
    ASSERT_EQ(m_score->systems().size(), 1u);
    EXPECT_EQ(m_score->nmeasures(), 3u);
    expectPlace(m_score->systems().front(), 50, 60, 90);

    m_score->undoRedo(true, nullptr);
    EXPECT_TRUE(EditFreeBlocks::isOffPage(m_score->systems().front()));
}

TEST_F(Engraving_FreeBlocksTests, editMeasures)
{
    edit([&] { EditFreeBlocks::placeBlock(m_score, m_score->systems().at(1), PointF(30, 100), 120); });
    const size_t systems = m_score->systems().size();
    const size_t pages = m_score->pages().size();
    const size_t measures = m_score->systems().at(1)->measures().size();

    auto check = [&](size_t expectedMeasures) {
        EXPECT_EQ(m_score->pages().size(), pages);
        ASSERT_EQ(m_score->systems().size(), systems);
        EXPECT_EQ(m_score->systems().at(1)->measures().size(), expectedMeasures);
        expectPlace(m_score->systems().at(1), 30, 100, 120);
    };

    // Before the first measure
    edit([&] { m_score->insertMeasure(m_score->systems().at(1)->first()); });
    check(measures + 1);

    // Without the first and the last
    edit([&] { m_score->deleteMeasures(m_score->systems().at(1)->first(), m_score->systems().at(1)->first()); });
    check(measures);
    edit([&] { m_score->deleteMeasures(m_score->systems().at(1)->last(), m_score->systems().at(1)->last()); });
    check(measures - 1);

    for (int i = 0; i < 3; ++i) {
        m_score->undoRedo(true, nullptr);
    }
    check(measures);

    // The page keeps its end when the last measure of its last block goes
    edit([&] {
        MeasureBase* last = m_score->pages().front()->systems().back()->last();
        m_score->deleteMeasures(last, last);
    });
    check(measures);

    // At the end of the score: the last block goes on
    const size_t lastMeasures = m_score->systems().back()->measures().size();
    edit([&] { EditFreeBlocks::placeBlock(m_score, m_score->systems().back(), PointF(30, 100), 120); });
    edit([&] { m_score->appendMeasures(2); });
    check(measures);
    EXPECT_EQ(m_score->systems().back()->measures().size(), lastMeasures + 2);
    expectPlace(m_score->systems().back(), 30, 100, 120);
}

//! After the selected measures: in their block, also when another one follows on the same page or on the next
TEST_F(Engraving_FreeBlocksTests, addMeasuresAfter)
{
    for (const bool lastOfPage : { false, true }) {
        const size_t index = lastOfPage ? m_score->pages().front()->systems().size() - 1 : 0;
        edit([&] { EditFreeBlocks::placeBlock(m_score, m_score->systems().at(index), PointF(30, 60), 150); });
        const size_t pages = m_score->pages().size();
        const size_t systems = m_score->systems().size();
        const size_t systemsOfPage = m_score->pages().front()->systems().size();
        const size_t measures = m_score->systems().at(index)->measures().size();
        const size_t nextMeasures = m_score->systems().at(index + 1)->measures().size();

        auto check = [&](size_t expectedMeasures) {
            EXPECT_EQ(m_score->pages().size(), pages);
            ASSERT_EQ(m_score->systems().size(), systems);
            EXPECT_EQ(m_score->pages().front()->systems().size(), systemsOfPage);
            EXPECT_EQ(m_score->systems().at(index)->measures().size(), expectedMeasures);
            EXPECT_EQ(m_score->systems().at(index + 1)->measures().size(), nextMeasures);
            expectPlace(m_score->systems().at(index), 30, 60, 150);
        };

        edit([&] {
            Score::InsertMeasureOptions options;
            options.moveSignaturesClef = false;
            options.joinPreviousBlock = true;
            MeasureBase* next = m_score->systems().at(index)->last()->next();
            for (int i = 0; i < 3; ++i) {
                m_score->insertMeasure(next, options);
            }
        });
        check(measures + 3);

        edit([&] { EditFreeBlocks::addMeasures(m_score, m_score->systems().at(index), 2); });
        check(measures + 5);

        m_score->undoRedo(true, nullptr);
        check(measures + 3);
        m_score->undoRedo(true, nullptr);
        check(measures);
    }

    // Without measures: the only one becomes longer
    edit([&] { EditFreeBlocks::addBlock(m_score, m_score->pages().front(), { PointF(20, 200), 100, String(), true }, 2); });
    const System* free = m_score->pages().front()->systems().back();
    ASSERT_EQ(free->measures().size(), 1u);
    const Fraction ticks = free->firstMeasure()->ticks();
    const Fraction timesig = free->firstMeasure()->timesig();
    edit([&] { EditFreeBlocks::addMeasures(m_score, m_score->pages().front()->systems().back(), 3); });
    free = m_score->pages().front()->systems().back();
    ASSERT_EQ(free->measures().size(), 1u);
    EXPECT_EQ(free->firstMeasure()->ticks(), ticks + timesig * 3);
}

TEST_F(Engraving_FreeBlocksTests, pages)
{
    const size_t pages = m_score->pages().size();
    const size_t firstPageSystems = m_score->pages().at(0)->systems().size();
    const size_t secondPageSystems = m_score->pages().at(1)->systems().size();

    PageObject onSecond;
    onSecond.page = 1;
    edit([&] { EditFreeBlocks::setPageObjects(m_score, { onSecond }); });

    // A blank page between the first and the second
    edit([&] { EditFreeBlocks::addPage(m_score, m_score->pages().at(0)); });
    ASSERT_EQ(m_score->pages().size(), pages + 1);
    EXPECT_EQ(m_score->pages().at(0)->systems().size(), firstPageSystems);
    ASSERT_EQ(m_score->pages().at(1)->systems().size(), 1u);
    EXPECT_TRUE(EditFreeBlocks::isOffPage(m_score->pages().at(1)->systems().front()));
    EXPECT_EQ(m_score->pages().at(2)->systems().size(), secondPageSystems);
    EXPECT_EQ(m_score->pageObjects().front().page, 2);

    // Two blocks there
    edit([&] { EditFreeBlocks::addBlock(m_score, m_score->pages().at(1), { PointF(20, 30), 80 }, 2); });
    edit([&] { EditFreeBlocks::addBlock(m_score, m_score->pages().at(1), { PointF(20, 90), 80 }, 1); });
    ASSERT_EQ(m_score->pages().size(), pages + 1);
    ASSERT_EQ(m_score->pages().at(1)->systems().size(), 2u);
    expectPlace(m_score->pages().at(1)->systems().at(0), 20, 30, 80);
    expectPlace(m_score->pages().at(1)->systems().at(1), 20, 90, 80);
    EXPECT_EQ(m_score->pages().at(2)->systems().size(), secondPageSystems);

    // And without the page
    edit([&] { EditFreeBlocks::removePage(m_score, m_score->pages().at(1)); });
    EXPECT_EQ(m_score->pages().size(), pages);
    EXPECT_EQ(m_score->pages().at(0)->systems().size(), firstPageSystems);
    EXPECT_EQ(m_score->pageObjects().front().page, 1);

    m_score->undoRedo(true, nullptr);
    EXPECT_EQ(m_score->pages().size(), pages + 1);
    EXPECT_EQ(m_score->pages().at(1)->systems().size(), 2u);
}

TEST_F(Engraving_FreeBlocksTests, moveToPage)
{
    auto pitchAt = [this](const System* s) {
        const EngravingItem* item = s->firstMeasure()->first(SegmentType::ChordRest)->element(0);
        return item && item->isChord() ? toChord(item)->upNote()->pitch() : -1;
    };

    edit([&] {
        Segment* segment = m_score->systems().at(1)->firstMeasure()->first(SegmentType::ChordRest);
        m_score->setNoteRest(segment, 0, NoteVal(67), Fraction(1, 4));
    });
    ASSERT_EQ(pitchAt(m_score->systems().at(1)), 67);

    const size_t measures = m_score->nmeasures();
    const size_t blockMeasures = m_score->systems().at(1)->measures().size();
    const size_t firstPageSystems = m_score->pages().at(0)->systems().size();
    const size_t secondPageSystems = m_score->pages().at(1)->systems().size();

    edit([&] { EditFreeBlocks::placeBlock(m_score, m_score->systems().at(1), PointF(20, 100), 90); });
    edit([&] { EditFreeBlocks::moveToPage(m_score, m_score->systems().at(1), m_score->pages().at(1), PointF(40, 200)); });

    EXPECT_EQ(m_score->nmeasures(), measures);
    EXPECT_EQ(m_score->pages().at(0)->systems().size(), firstPageSystems - 1);
    ASSERT_EQ(m_score->pages().at(1)->systems().size(), secondPageSystems + 1);
    const System* moved = m_score->pages().at(1)->systems().back();
    expectPlace(moved, 40, 200, 90);
    EXPECT_EQ(moved->measures().size(), blockMeasures);
    EXPECT_EQ(pitchAt(moved), 67);

    edit([&] { EditFreeBlocks::duplicateBlock(m_score, m_score->pages().at(1)->systems().back(), PointF(40, 230)); });
    EXPECT_EQ(pitchAt(m_score->pages().at(1)->systems().back()), 67);

    m_score->undoRedo(true, nullptr);
    m_score->undoRedo(true, nullptr);
    EXPECT_EQ(m_score->pages().at(0)->systems().size(), firstPageSystems);
    EXPECT_EQ(pitchAt(m_score->systems().at(1)), 67);
}

TEST_F(Engraving_FreeBlocksTests, freeTime)
{
    FreeBlock block { PointF(20, 100), 100, String(), true };
    edit([&] { EditFreeBlocks::addBlock(m_score, m_score->pages().back(), block, 2); });
    System* system = m_score->systems().back();
    ASSERT_EQ(system->measures().size(), 1u);
    Measure* measure = system->firstMeasure();
    ASSERT_EQ(measure->ticks(), Fraction(2, 1));

    // A note in the middle, by its position
    m_score->inputState().setNoteEntryMode(true);
    m_score->inputState().setTrack(0);
    m_score->inputState().setSegment(measure->first(SegmentType::ChordRest));
    m_score->inputState().setDuration(TDuration(DurationType::V_QUARTER));
    m_score->inputState().setRest(false);

    const double startX = measure->first(SegmentType::ChordRest)->x();
    EXPECT_LT(startX, measure->width() * 0.25); // the time begins after the clef
    const double timeWidth = measure->width() - startX;
    const PointF at = measure->canvasPos() + PointF(startX + timeWidth * 0.53125 * 1.001, 0.0);
    edit([&] { EXPECT_TRUE(m_score->putNote(at, false, false)); });
    m_score->inputState().setNoteEntryMode(false);

    measure = m_score->systems().back()->firstMeasure();
    const Segment* noteSegment = nullptr;
    for (const Segment* s = measure->first(SegmentType::ChordRest); s; s = s->next(SegmentType::ChordRest)) {
        // The position is the time
        EXPECT_NEAR(s->x(), startX + timeWidth * s->rtick().toDouble() / 2.0, 1.0);
        if (s->element(0) && s->element(0)->isChord()) {
            noteSegment = s;
        }
    }
    ASSERT_TRUE(noteSegment);
    EXPECT_EQ(noteSegment->rtick(), Fraction(17, 16));
}

TEST_F(Engraving_FreeBlocksTests, partsAndObjects)
{
    const String partId = String::number(size_t(m_score->parts().front()->id().toUint64()));
    edit([&] { EditFreeBlocks::setParts(m_score, m_score->systems().at(1), partId); });
    edit([&] { EditFreeBlocks::setFreeTime(m_score, m_score->systems().at(1), true); });

    PageObject text;
    text.type = PageObject::Type::Text;
    text.page = 1;
    text.rect = RectF(10, 20, 60, 12);
    PageText::Run plain;
    plain.text = u"two ";
    PageText::Run styled;
    styled.text = u"styles < & >";
    styled.font = u"FreeSans";
    styled.size = 21.5;
    styled.bold = true;
    styled.underline = true;
    styled.color = Color(10, 20, 200);
    text.text.verticalAlign = 1;
    text.text.paragraphs = { { 1, { plain, styled } }, { 2, { plain } } };
    text.fill = Color(255, 200, 0, 128);
    text.rotation = 30;
    text.group = 4;
    PageObject arrow;
    arrow.type = PageObject::Type::Line;
    arrow.shape = u"curve";
    arrow.endHead = PageObject::ArrowHead::Open;
    arrow.dash = 2;
    arrow.lineWidth = 0.05;
    arrow.rect = RectF(50, 60, -20, 30);
    arrow.behind = true;
    PageObject pen;
    pen.type = PageObject::Type::Pen;
    pen.points = { PointF(0, 0), PointF(0.5, 1), PointF(1, 0.25) };
    PageObject image;
    image.type = PageObject::Type::Image;
    image.page = PageObject::EVERY_PAGE;
    const std::vector<uint8_t> bytes { 0, 255, 1, 128, 7, 9, 200 };
    image.image = muse::ByteArray(bytes.data(), bytes.size());
    image.crop = RectF(0.25, 0.1, 0.5, 0.8);
    image.opacity = 0.4;
    edit([&] { EditFreeBlocks::setPageObjects(m_score, { text, arrow, pen, image }); });

    const String fileName(u"freeblocks-objects.mscx");
    ASSERT_TRUE(ScoreRW::saveScore(m_score, fileName));
    MasterScore* read = ScoreRW::readScore(fileName, true);
    ASSERT_TRUE(read);
    EXPECT_EQ(read->systems().at(1)->first()->freeBlockParts(), partId);
    EXPECT_TRUE(read->systems().at(1)->first()->freeBlockTime());
    ASSERT_EQ(read->pageObjects().size(), 4u);
    const PageObject& t = read->pageObjects().at(0);
    EXPECT_TRUE(t.text == text.text);
    EXPECT_EQ(t.rotation, 30);
    EXPECT_EQ(t.group, 4);
    EXPECT_EQ(t.page, 1);
    EXPECT_EQ(t.fill, text.fill);
    EXPECT_EQ(read->pageObjects().at(1).type, PageObject::Type::Line);
    EXPECT_EQ(read->pageObjects().at(1).endHead, PageObject::ArrowHead::Open);
    EXPECT_EQ(read->pageObjects().at(1).shape, u"curve");
    EXPECT_NEAR(read->pageObjects().at(1).lineWidth, 0.05, 0.0001);
    EXPECT_NEAR(read->pageObjects().at(1).rect.width(), -20, 0.001);
    EXPECT_TRUE(read->pageObjects().at(1).behind);
    EXPECT_EQ(read->pageObjects().at(2).points.size(), 3u);
    EXPECT_EQ(read->pageObjects().at(3).page, PageObject::EVERY_PAGE);
    ASSERT_EQ(read->pageObjects().at(3).image.size(), bytes.size());
    EXPECT_TRUE(read->pageObjects().at(3).image == image.image);
    EXPECT_NEAR(read->pageObjects().at(3).crop.x(), 0.25, 1e-6);
    EXPECT_NEAR(read->pageObjects().at(3).crop.y(), 0.1, 1e-6);
    EXPECT_NEAR(read->pageObjects().at(3).crop.width(), 0.5, 1e-6);
    EXPECT_NEAR(read->pageObjects().at(3).crop.height(), 0.8, 1e-6);
    EXPECT_NEAR(read->pageObjects().at(3).opacity, 0.4, 1e-6);
    delete read;

    m_score->undoRedo(true, nullptr);
    EXPECT_TRUE(m_score->pageObjects().empty());
}

//! The names of the parts are made again with every layout: their places are kept by the measures
TEST_F(Engraving_FreeBlocksTests, instrumentNames)
{
    auto nameOf = [](const Score* score, size_t system) -> InstrumentName* {
        const System* s = score->systems().at(system);
        return s->staff(0)->instrumentNames.empty() ? nullptr : s->staff(0)->instrumentNames.front();
    };

    m_score->style().set(Sid::hideInstrumentNameIfOneInstrument, false);
    m_score->parts().front()->setLongName(u"Violino");
    m_score->parts().front()->setShortName(u"Vl.");
    m_score->doLayout();

    ASSERT_TRUE(nameOf(m_score, 0));
    ASSERT_TRUE(nameOf(m_score, 1));
    const PointF before = nameOf(m_score, 0)->pagePos();
    const PointF other = nameOf(m_score, 1)->pagePos();
    const double x = m_score->systems().at(0)->firstMeasure()->pagePos().x();
    const PointF move(-20.0, 35.0);

    edit([&] {
        InstrumentName* name = nameOf(m_score, 0);
        name->undoChangeProperty(Pid::OFFSET, name->offset() + move, PropertyFlags::NOSTYLE);
    });
    auto expectMoved = [&](const Score* score) {
        ASSERT_TRUE(nameOf(score, 0));
        EXPECT_NEAR(nameOf(score, 0)->pagePos().x(), before.x() + move.x(), 0.1);
        EXPECT_NEAR(nameOf(score, 0)->pagePos().y(), before.y() + move.y(), 0.1);
        EXPECT_NEAR(nameOf(score, 1)->pagePos().y(), other.y(), 0.1);
        EXPECT_NEAR(score->systems().at(0)->firstMeasure()->pagePos().x(), x, 0.1); // the music stays
    };
    expectMoved(m_score);
    m_score->doLayout();
    expectMoved(m_score);

    const String fileName(u"freeblocks-names.mscx");
    ASSERT_TRUE(ScoreRW::saveScore(m_score, fileName));
    MasterScore* read = ScoreRW::readScore(fileName, true);
    ASSERT_TRUE(read);
    expectMoved(read);
    delete read;

    m_score->undoRedo(true, nullptr);
    EXPECT_NEAR(nameOf(m_score, 0)->pagePos().y(), before.y(), 0.1);
}

TEST_F(Engraving_FreeBlocksTests, copyAndPaste)
{
    const size_t systems = m_score->systems().size();
    const System* source = m_score->systems().at(1);
    const size_t measures = source->measures().size();
    edit([&] { EditFreeBlocks::placeBlock(m_score, source, PointF(30, 100), 80); });

    FreeBlockCopy copy = EditFreeBlocks::copyBlock(m_score, m_score->systems().at(1));
    EXPECT_EQ(copy.lengths.size(), measures);
    copy.block.pos = PointF(40, 220);
    edit([&] { ASSERT_TRUE(EditFreeBlocks::pasteBlock(m_score, m_score->pages().front(), copy)); });

    EXPECT_EQ(m_score->systems().size(), systems + 1);
    const System* pasted = nullptr;
    for (const System* s : m_score->systems()) {
        if (s->isFreeBlock() && std::abs(s->y() / DPMM - 220) < 0.01) {
            pasted = s;
        }
    }
    ASSERT_TRUE(pasted);
    expectPlace(pasted, 40, 220, 80);
    EXPECT_EQ(pasted->measures().size(), measures);

    m_score->undoRedo(true, nullptr);
    EXPECT_EQ(m_score->systems().size(), systems);
}

//! As written before the shapes had a name and the texts more styles
TEST_F(Engraving_FreeBlocksTests, readOldObjects)
{
    const muse::ByteArray data = muse::ByteArray(
        "<PageObjects>"
        "<PageObject type=\"text\" page=\"0\"><rect x=\"19\" y=\"8\" w=\"68\" h=\"9\"/><color r=\"200\" g=\"0\" b=\"0\" a=\"255\"/>"
        "<lineWidth>0.4</lineWidth><fontSize>14</fontSize><bold>1</bold><italic>0</italic><text>Studio</text></PageObject>"
        "<PageObject type=\"rectangle\" page=\"0\"><rect x=\"1\" y=\"2\" w=\"3\" h=\"4\"/><lineWidth>1</lineWidth></PageObject>"
        "<PageObject type=\"arrow\" page=\"1\"><rect x=\"1\" y=\"2\" w=\"3\" h=\"4\"/><lineWidth>1</lineWidth></PageObject>"
        "</PageObjects>");
    XmlReader xml(data);
    ASSERT_TRUE(xml.readNextStartElement());
    const std::vector<PageObject> objects = readPageObjects(xml);
    ASSERT_EQ(objects.size(), 3u);
    ASSERT_EQ(objects.at(0).text.paragraphs.size(), 1u);
    const PageText::Run& run = objects.at(0).text.paragraphs.front().runs.front();
    EXPECT_EQ(run.text, u"Studio");
    EXPECT_EQ(run.size, 14);
    EXPECT_TRUE(run.bold);
    EXPECT_EQ(run.color, Color(200, 0, 0));
    EXPECT_EQ(objects.at(1).type, PageObject::Type::Shape);
    EXPECT_EQ(objects.at(2).type, PageObject::Type::Line);
    EXPECT_NE(objects.at(2).endHead, PageObject::ArrowHead::None);
}
