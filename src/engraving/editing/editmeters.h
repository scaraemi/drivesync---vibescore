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

#include <set>
#include <vector>

#include "../types/fraction.h"
#include "../types/types.h"

namespace mu::engraving {
class MasterScore;
class Measure;
class Score;
class Staff;
class TDuration;

//! Different time signatures in different instruments, with the same note values: a quarter note lasts the same
//! everywhere, so the barlines meet only now and then (see TimeSig::ownMeter, Staff::meterBar).
//! The measures of the score are made as long as the distance between two of these meetings:
//! no note has to be split and tied where its own staff has no barline.
class EditMeters
{
public:
    using Measures = std::set<const Measure*>;

    //! From this measure to the next change of time signature. sig: not valid, or zero: like the score
    static void setMeter(Score* score, Measure* first, const std::vector<staff_idx_t>& staves, const Fraction& sig);

    //! Those with a meter of one instrument, from there on
    static Measures polymetricMeasures(const MasterScore* score, const Fraction& tick);

    //! The lengths of the measures, after a change of the meters. before: polymetricMeasures before the change
    static void arrange(MasterScore* score, const Fraction& tick, const Measures& before = {});

    //! The measures of the score between two meetings of the barlines. 1: no other meters, or they meet too far away
    static int measuresToMeeting(const Measure* measure);

    //! The notes and rests over a barline of their staff
    static void splitAtBarlines(MasterScore* score);

    //! For a note or a rest inside a measure of the staff
    static std::vector<TDuration> durations(const Staff* staff, const Measure* measure, const Fraction& tick, const Fraction& length,
                                            bool isRest, int maxDots);
};
}
