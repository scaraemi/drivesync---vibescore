#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "pluginterfaces/base/funknown.h"

namespace scorebridge {

enum ParamId : uint32_t {
    kVolume = 0,   // -40 .. +12 dB
    kSound,        // the built-in sound (SoundFont) on/off
    kMidiOut,      // the score's notes to the MIDI output on/off
    kTranspose,    // -24 .. +24 semitones, sound and MIDI output
    kNumParams,
};

inline double volumeDb(double n) { return -40.0 + 52.0 * n; }
inline double volumeNorm(double db) { return std::clamp((db + 40.0) / 52.0, 0.0, 1.0); }
inline int transposeSemis(double n) { return int(std::lround(n * 48.0)) - 24; }

inline const double kDefaults[kNumParams] = { volumeNorm(0.0), 1.0, 1.0, 0.5 };

static const Steinberg::FUID kProcessorUid(0x5C0B7E1D, 0x8A2F4C3B, 0x9E61D2A4, 0x7B05F318);
static const Steinberg::FUID kControllerUid(0x5C0B7E1D, 0x8A2F4C3B, 0x9E61D2A4, 0x7B05F319);
}
