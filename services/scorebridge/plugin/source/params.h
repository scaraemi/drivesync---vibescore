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
    kSyncId,       // which <configDir>/sync file is this plugin's: id / 2^20 (sync.h); set by the plugin, not to touch
    kSource,       // the notes that sound: 0 the score (the plugin plays it), 1 the track's MIDI (the DAW script's clip)
    kTempoToDaw,   // the DAW scripts give the project this score's tempi and time signatures
    kNumParams,
};

enum Source { kSourceScore = 0, kSourceTrack = 1 };
inline int sourceOf(double n) { return n >= 0.5 ? kSourceTrack : kSourceScore; }

inline double volumeDb(double n) { return -40.0 + 52.0 * n; }
inline double volumeNorm(double db) { return std::clamp((db + 40.0) / 52.0, 0.0, 1.0); }
inline int transposeSemis(double n) { return int(std::lround(n * 48.0)) - 24; }

inline const double kDefaults[kNumParams] = { volumeNorm(0.0), 1.0, 1.0, 0.5, 0.0, 0.0, 1.0 };

static const Steinberg::FUID kProcessorUid(0x5C0B7E1D, 0x8A2F4C3B, 0x9E61D2A4, 0x7B05F318);
static const Steinberg::FUID kControllerUid(0x5C0B7E1D, 0x8A2F4C3B, 0x9E61D2A4, 0x7B05F319);
}
