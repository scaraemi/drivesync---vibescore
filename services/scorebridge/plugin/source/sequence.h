// The score as MuseScore exports it to MIDI (repeats unrolled), ready to be played by the DAW's clock.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace scorebridge {

//! Channels: port * 16 + MIDI channel (MuseScore puts more than 16 instrument channels on further ports)
constexpr int kMaxChannels = 128;

struct Event {
    int64_t tick = 0;
    uint8_t channel = 0;   // 0..kMaxChannels-1
    uint8_t status = 0;    // 0x80..0xE0 (channel bits cleared)
    uint8_t d1 = 0;
    uint8_t d2 = 0;
    int64_t offTick = -1;  // note on: where its note off is (-1: never)
};

struct Tempo {
    int64_t tick = 0;
    double usPerQuarter = 500000.0;
    double seconds = 0;    // at tick
};

struct TimeSig {
    int64_t tick = 0;
    int numerator = 4;
    int denominator = 4;
};

struct Sequence {
    int division = 480;            // ticks per quarter note
    std::vector<Event> events;     // sorted by tick; at the same tick: note offs, then the rest, then note ons
    std::vector<Tempo> tempos;     // at least one (tick 0)
    std::vector<TimeSig> timeSigs; // at least one (tick 0)
    int64_t endTick = 0;
    int channels = 16;             // channels used (multiple of 16)

    double tickToSeconds(double tick) const;
    double secondsToTick(double seconds) const;
};

//! Parses a Standard MIDI File (format 0 or 1). Empty on error, with the reason in error.
std::shared_ptr<const Sequence> parseSmf(const uint8_t* data, size_t size, std::string* error = nullptr);
}
