// The score for the DAW's own scripts (services/scorebridge/daw): a VST3 plugin cannot put a clip on its track or
// change the project's tempo, so it writes what is needed and a script in the DAW does it.
//
// <configDir>/sync/<id>.sb, text, written again at every change of the score (atomically):
//     scorebridge 1
//     id <the plugin's Sync ID>          also its parameter "Sync ID" (id / 2^20), how a script finds the file
//     hash <hex>                         of the MIDI: changes when the score does
//     name <the DAW track's name>
//     division 480
//     end <quarter notes>
//     tempo <q> <bpm>                    quarter notes per minute (3 decimals: MIDI keeps microseconds), from q (in quarter notes from the start)
//     timesig <q> <numerator> <denominator>
//     note <q> <length q> <channel 0-15> <key> <velocity>
//     cc <q> <channel> <controller> <value>
//     program <q> <channel> <program>
//     bend <q> <channel> <0..16383>
// <configDir>/sync/<id>.mid: the same, as a MIDI file.
#pragma once

#include "sequence.h"

#include <cstdint>
#include <string>

namespace scorebridge {

constexpr int kSyncIdRange = 1 << 20;   // exact as a 32-bit float parameter value too (Ableton Live)

int newSyncId();
std::string syncDir();
uint64_t midiHash(const std::string& smf);
std::string syncText(const Sequence& seq, int id, const std::string& name, uint64_t hash);
//! Writes <id>.sb and <id>.mid; false if it could not
bool writeSync(int id, const std::string& name, const std::string& smf, const Sequence& seq);
}
