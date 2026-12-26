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

#include "engraving/dom/barline.h"
#include "engraving/dom/chord.h"
#include "engraving/dom/masterscore.h"
#include "engraving/dom/measure.h"
#include "engraving/dom/note.h"
#include "engraving/dom/rest.h"
#include "engraving/dom/staff.h"
#include "engraving/dom/system.h"
#include "engraving/dom/tie.h"
#include "engraving/dom/timesig.h"
#include "engraving/editing/editfreeblocks.h"
#include "engraving/editing/editmeters.h"

#include "utils/scorerw.h"

using namespace mu::engraving;

// Two staves in 4/4, with 16 or more measures locked four by four
static const String DATA(u"system_locks_data/system_locks-1.mscx");

class Engraving_MetersTests : public ::testing::Test
{
public:
    void SetUp() override
    {
        m_score = ScoreRW::readScore(DATA);
        ASSERT_TRUE(m_score);
        ASSERT_TRUE(m_score->firstMeasure()->timesig().identical(Fraction(4, 4)));
        ASSERT_EQ(m_score->nstaves(), 2u);
    }

    void TearDown() override
    {
        delete m_score;
    }

    template<typename Func>
    void edit(Func f)
    {
        m_score->startCmd(TranslatableString::untranslatable("Meters tests"));
        f();
        m_score->endCmd();
    }

    void setMeter(staff_idx_t staff, const Fraction& sig)
    {
        edit([&] { EditFreeBlocks::setMeter(m_score, m_score->systems().front(), { staff }, sig); });
    }

    //! Quarters from the beginning of the score
    static std::vector<double> barlines(const Score* score, staff_idx_t staff, const Fraction& end)
    {
        std::vector<double> result;
        for (const Measure* m = score->firstMeasure(); m; m = m->nextMeasure()) {
            for (const Segment* s = m->first(); s; s = s->next()) {
                if (s->segmentType() != SegmentType::BarLine && s->segmentType() != SegmentType::EndBarLine) {
                    continue;
                }
                const EngravingItem* bl = s->element(staff * VOICES);
                if (bl && s->enabled() && !bl->ldata()->isSkipDraw() && s->tick() <= end) {
                    result.push_back(s->tick().toDouble() * 4);
                }
            }
        }
        return result;
    }

    struct Item {
        double tick = 0.0;
        double ticks = 0.0;
        int pitch = 0; // 0: rest, -1: rest of a measure
        bool tied = false;
        bool operator==(const Item& i) const { return tick == i.tick && ticks == i.ticks && pitch == i.pitch && tied == i.tied; }
    };

    static std::vector<Item> music(const Score* score, staff_idx_t staff, const Fraction& end)
    {
        std::vector<Item> result;
        for (Segment* s = score->firstMeasure()->first(SegmentType::ChordRest); s && s->tick() < end;
             s = s->next1(SegmentType::ChordRest)) {
            const ChordRest* cr = s->cr(staff * VOICES);
            if (!cr) {
                continue;
            }
            Item item { s->tick().toDouble() * 4, cr->ticks().toDouble() * 4 };
            if (cr->isChord()) {
                item.pitch = toChord(cr)->notes().front()->pitch();
                item.tied = toChord(cr)->notes().front()->tieFor();
            } else if (cr->isFullMeasureRest()) {
                item.pitch = -1;
            }
            result.push_back(item);
        }
        return result;
    }

    void write(staff_idx_t staff, const Fraction& tick, int pitch, const Fraction& length)
    {
        edit([&] { m_score->setNoteRest(m_score->tick2segment(tick, false, SegmentType::ChordRest), staff * VOICES, NoteVal(pitch), length); });
    }

    void expectSane(const char* when)
    {
        const muse::Ret ret = m_score->sanityCheck();
        EXPECT_TRUE(ret) << when << ": " << ret.text();
    }

    MasterScore* m_score = nullptr;
};

static std::ostream& operator<<(std::ostream& s, const Engraving_MetersTests::Item& i)
{
    return s << "(" << i.tick << " " << i.ticks << " " << i.pitch << (i.tied ? " tied)" : ")");
}

TEST_F(Engraving_MetersTests, barlinesOfEachStaff)
{
    const Fraction end(6, 1);
    const std::vector<double> four { 4, 8, 12, 16, 20, 24 };
    const Fraction length = m_score->endTick();
    EXPECT_EQ(barlines(m_score, 1, end), four);

    setMeter(1, Fraction(3, 4));
    expectSane("3/4");
    EXPECT_EQ(barlines(m_score, 0, end), four);
    EXPECT_EQ(barlines(m_score, 1, end), std::vector<double>({ 3, 6, 9, 12, 15, 18, 21, 24 }));
    EXPECT_TRUE(m_score->firstMeasure()->timesig().identical(Fraction(4, 4)));
    EXPECT_EQ(m_score->firstMeasure()->ticks(), Fraction(12, 4));
    EXPECT_EQ(music(m_score, 1, Fraction(6, 4)), std::vector<Item>({ { 0, 3, -1 }, { 3, 3, -1 } }));

    // Saved and read
    ASSERT_TRUE(ScoreRW::saveScore(m_score, u"meters_tests.mscx"));
    MasterScore* copy = ScoreRW::readScore(u"meters_tests.mscx", true);
    ASSERT_TRUE(copy);
    EXPECT_EQ(barlines(copy, 0, end), four);
    EXPECT_EQ(barlines(copy, 1, end), barlines(m_score, 1, end));
    EXPECT_EQ(music(copy, 1, end), music(m_score, 1, end));
    EXPECT_TRUE(copy->firstMeasure()->timesig().identical(Fraction(4, 4)));
    EXPECT_EQ(copy->endTick(), m_score->endTick());
    EXPECT_TRUE(copy->sanityCheck());
    delete copy;

    // Undo, redo
    m_score->undoRedo(true, nullptr);
    EXPECT_EQ(m_score->endTick(), length);
    EXPECT_EQ(barlines(m_score, 1, end), four);
    m_score->undoRedo(false, nullptr);
    EXPECT_EQ(barlines(m_score, 1, end).size(), 8u);

    // Another one, then back to that of the score
    setMeter(1, Fraction(5, 8));
    expectSane("5/8");
    EXPECT_EQ(barlines(m_score, 1, Fraction(5, 2)), std::vector<double>({ 2.5, 5, 7.5, 10 }));
    setMeter(1, Fraction());
    expectSane("like the score");
    EXPECT_EQ(barlines(m_score, 1, end), four);
    EXPECT_EQ(m_score->firstMeasure()->ticks(), Fraction(4, 4));
    EXPECT_EQ(music(m_score, 1, Fraction(1, 1)), std::vector<Item>({ { 0, 4, -1 } }));
}

TEST_F(Engraving_MetersTests, farMeetings)
{
    // They would meet after 11 measures, too many for a line
    setMeter(1, Fraction(11, 16));
    expectSane("11/16");
    EXPECT_EQ(m_score->firstMeasure()->ticks(), Fraction(16, 4));
    EXPECT_EQ(barlines(m_score, 1, Fraction(22, 8)), std::vector<double>({ 2.75, 5.5, 8.25, 11 }));

    // 3/4, 4/4 and 5/4 meet after 15 measures: here it is where two of the three do
    edit([&] { EditFreeBlocks::setMeter(m_score, m_score->systems().front(), { 0 }, Fraction(5, 4)); });
    setMeter(1, Fraction(3, 4));
    expectSane("5/4 and 3/4");
    EXPECT_EQ(m_score->firstMeasure()->ticks(), Fraction(12, 4));
    write(0, Fraction(10, 4), 60, Fraction(5, 4));
    expectSane("note");
    EXPECT_EQ(barlines(m_score, 0, Fraction(16, 4)), std::vector<double>({ 5, 10, 15 }));
}

TEST_F(Engraving_MetersTests, notes)
{
    write(1, Fraction(0, 1), 60, Fraction(4, 4)); // before the change
    setMeter(1, Fraction(3, 4));
    expectSane("change");
    EXPECT_EQ(music(m_score, 1, Fraction(6, 4)), std::vector<Item>({ { 0, 3, 60, true }, { 3, 1, 60 }, { 4, 1, 0 }, { 5, 1, 0 } }));

    // Over the barline of the other staff only: one note. Over its own: two
    write(1, Fraction(3, 4), 62, Fraction(3, 4));
    write(0, Fraction(0, 1), 65, Fraction(3, 4));
    write(0, Fraction(3, 4), 64, Fraction(2, 4));
    expectSane("write");
    EXPECT_EQ(music(m_score, 1, Fraction(6, 4)), std::vector<Item>({ { 0, 3, 60 }, { 3, 3, 62 } }));
    const std::vector<Item> first = music(m_score, 0, Fraction(5, 4));
    ASSERT_GE(first.size(), 2u);
    EXPECT_EQ(first.at(first.size() - 2), Item({ 3, 1, 64, true }));
    EXPECT_EQ(first.back(), Item({ 4, 1, 64, false }));

    // Longer after it is written
    edit([&] {
        ChordRest* cr = m_score->findCR(Fraction(3, 4), VOICES);
        m_score->changeCRlen(cr, Fraction(4, 4));
    });
    expectSane("longer");
    EXPECT_EQ(music(m_score, 1, Fraction(7, 4)), std::vector<Item>({ { 0, 3, 60 }, { 3, 3, 62, true }, { 6, 1, 62 } }));

    // The other voice
    edit([&] {
        m_score->setNoteRest(m_score->tick2segment(Fraction(3, 4), false, SegmentType::ChordRest), VOICES + 1, NoteVal(72), Fraction(4, 4));
    });
    expectSane("voice 2");

    for (int i = 0; i < 6; ++i) {
        m_score->undoRedo(true, nullptr);
    }
    expectSane("undo");
    EXPECT_EQ(music(m_score, 1, Fraction(4, 4)), std::vector<Item>({ { 0, 4, 60 } }));
}

TEST_F(Engraving_MetersTests, back)
{
    write(1, Fraction(0, 1), 60, Fraction(1, 4));
    write(1, Fraction(1, 4), 62, Fraction(1, 4));
    write(1, Fraction(2, 4), 64, Fraction(2, 4));
    write(1, Fraction(4, 4), 65, Fraction(4, 4));
    const std::vector<Item> before = music(m_score, 1, Fraction(12, 4));

    // What a barline divides is one note again when the barline goes away
    for (const Fraction& sig : { Fraction(3, 4), Fraction(3, 8), Fraction(5, 16), Fraction(3, 4), Fraction(5, 4) }) {
        setMeter(1, sig);
        expectSane("change");
    }
    setMeter(1, Fraction(3, 4));
    expectSane("three");
    EXPECT_EQ(music(m_score, 1, Fraction(9, 4)),
              std::vector<Item>({ { 0, 1, 60 }, { 1, 1, 62 }, { 2, 1, 64, true }, { 3, 1, 64 }, { 4, 2, 65, true }, { 6, 2, 65 },
                                  { 8, 1, 0 } }));
    setMeter(1, Fraction());
    expectSane("back");
    EXPECT_EQ(music(m_score, 1, Fraction(12, 4)), before);

    for (int i = 0; i < 7; ++i) {
        m_score->undoRedo(true, nullptr);
    }
    expectSane("undo");
    EXPECT_EQ(music(m_score, 1, Fraction(12, 4)), before);
}

TEST_F(Engraving_MetersTests, blocks)
{
    edit([&] { EditFreeBlocks::placeBlock(m_score, m_score->systems().front(), PointF(20, 30), 150); });
    const System* second = m_score->systems().at(1);
    const Fraction secondTick = second->first()->tick();
    ASSERT_EQ(secondTick, Fraction(4, 1));

    // The block is empty: it goes on to where the barlines meet
    setMeter(1, Fraction(3, 4));
    expectSane("block");
    const System* block = m_score->systems().front();
    EXPECT_TRUE(block->isFreeBlock());
    EXPECT_NEAR(block->x() / DPMM, 20, 0.01);
    EXPECT_NEAR(block->width() / DPMM, 150, 0.01);
    EXPECT_EQ(block->first()->tick(), Fraction(0, 1));
    EXPECT_EQ(block->last()->endTick(), Fraction(6, 1));
    EXPECT_EQ(m_score->systems().at(1)->first()->tick(), Fraction(6, 1));

    edit([&] { EditFreeBlocks::addMeasures(m_score, m_score->systems().front(), 3); });
    expectSane("add");
    EXPECT_EQ(m_score->systems().front()->last()->endTick(), Fraction(9, 1));
    EXPECT_EQ(m_score->systems().front()->last()->ticks(), Fraction(3, 1));

    m_score->undoRedo(true, nullptr);
    m_score->undoRedo(true, nullptr);
    EXPECT_EQ(m_score->systems().front()->last()->endTick(), Fraction(4, 1));
    EXPECT_NEAR(m_score->systems().front()->x() / DPMM, 20, 0.01);
}
