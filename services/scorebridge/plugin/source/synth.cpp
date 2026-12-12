#include "synth.h"

#include "config.h"

#include <fluidsynth.h>

#include <mutex>

// FluidSynth's own, not in its public headers (fluid_synth.c): empty the effects' delay lines
extern "C" int fluid_synth_reset_reverb(fluid_synth_t* synth);
extern "C" int fluid_synth_reset_chorus(fluid_synth_t* synth);

namespace scorebridge {
namespace {
//! FluidSynth is built without threads (NO_THREADS, as in MuseScore): its sample cache, shared by every instance
//! of the plugin in the host, has no lock of its own. Creating and destroying synths take this one.
std::mutex& fluidMutex()
{
    static std::mutex m;
    return m;
}

void quietLogs()
{
    static bool done = false;
    if (!done) {
        for (int level : { FLUID_PANIC, FLUID_ERR, FLUID_WARN, FLUID_INFO, FLUID_DBG }) {
            fluid_set_log_function(level, nullptr, nullptr);
        }
        done = true;
    }
}
}

std::unique_ptr<Synth> Synth::create(const std::string& soundFont, double sampleRate, int channels, std::string* error)
{
    std::lock_guard<std::mutex> lock(fluidMutex());
    quietLogs();
    auto fail = [error](fluid_settings_t* settings, fluid_synth_t* synth, const std::string& why) {
        if (synth) {
            delete_fluid_synth(synth);
        }
        if (settings) {
            delete_fluid_settings(settings);
        }
        if (error) {
            *error = why;
        }
        return std::unique_ptr<Synth>();
    };
    fluid_settings_t* settings = new_fluid_settings();
    if (!settings) {
        return fail(nullptr, nullptr, "FluidSynth: no memory");
    }
    fluid_settings_setnum(settings, "synth.sample-rate", sampleRate);
    fluid_settings_setint(settings, "synth.midi-channels", channels);
    fluid_settings_setint(settings, "synth.polyphony", 512);
    fluid_settings_setnum(settings, "synth.gain", 0.5);
    fluid_settings_setint(settings, "synth.reverb.active", 1);
    fluid_settings_setint(settings, "synth.chorus.active", 1);
    fluid_settings_setint(settings, "synth.cpu-cores", 1);
    fluid_synth_t* synth = new_fluid_synth(settings);
    if (!synth) {
        return fail(settings, nullptr, "FluidSynth could not start");
    }
    if (soundFont.empty()) {
        return fail(settings, synth, "no SoundFont");
    }
    if (fluid_synth_sfload(synth, nativeCPath(soundFont).c_str(), 1) == FLUID_FAILED) {
        return fail(settings, synth, "the SoundFont could not be read: " + soundFont);
    }
    std::unique_ptr<Synth> s(new Synth);
    s->m_settings = settings;
    s->m_synth = synth;
    s->m_soundFont = soundFont;
    s->m_rate = sampleRate;
    s->m_channels = channels;
    s->setupDrums();
    return s;
}

void Synth::setupDrums()
{
    // Channel 10 of every port is a drum kit (FluidSynth makes only the very first one so)
    for (int ch = 9; ch < m_channels; ch += 16) {
        fluid_synth_set_channel_type(m_synth, ch, CHANNEL_TYPE_DRUM);
        fluid_synth_bank_select(m_synth, ch, 128);
        fluid_synth_program_change(m_synth, ch, 0);
    }
}

void Synth::reset()
{
    fluid_synth_all_sounds_off(m_synth, -1);
    fluid_synth_reset_reverb(m_synth);
    fluid_synth_reset_chorus(m_synth);
}

Synth::~Synth()
{
    std::lock_guard<std::mutex> lock(fluidMutex());
    if (m_synth) {
        delete_fluid_synth(m_synth);
    }
    if (m_settings) {
        delete_fluid_settings(m_settings);
    }
}

void Synth::midi(int ch, int status, int d1, int d2)
{
    if (ch < 0 || ch >= m_channels) {
        return;
    }
    switch (status) {
    case 0x80: fluid_synth_noteoff(m_synth, ch, d1); break;
    case 0x90: fluid_synth_noteon(m_synth, ch, d1, d2); break;
    case 0xA0: fluid_synth_key_pressure(m_synth, ch, d1, d2); break;
    case 0xB0: fluid_synth_cc(m_synth, ch, d1, d2); break;
    case 0xC0: fluid_synth_program_change(m_synth, ch, d1); break;
    case 0xD0: fluid_synth_channel_pressure(m_synth, ch, d1); break;
    case 0xE0: fluid_synth_pitch_bend(m_synth, ch, d1 | d2 << 7); break;
    default: break;
    }
}

void Synth::render(float* left, float* right, int frames)
{
    fluid_synth_write_float(m_synth, frames, left, 0, 1, right, 0, 1);
}

void Synth::setSampleRate(double rate)
{
    if (rate != m_rate) {
        fluid_synth_set_sample_rate(m_synth, float(rate));   // deprecated in 2.4 in favour of a new synth: not here
        m_rate = rate;
    }
}

void Synth::allSoundsOff()
{
    fluid_synth_all_sounds_off(m_synth, -1);
}

std::string defaultSoundFont()
{
    return findMuseScore().soundFont;
}
}

//! FluidSynth's hook for the Ogg Vorbis samples of .sf3 files (EXTERN_VORBIS_SUPPORT): stb_vorbis, as in MuseScore
extern "C" int stb_vorbis_decode_memory(const unsigned char* mem, int len, int* channels, int* sample_rate, short** output);

extern "C" int vorbis_decode_memory(const unsigned char* mem, unsigned int len, short** output, unsigned int* channels,
                                    unsigned int* sample_rate)
{
    int c = 0, r = 0;
    const int n = stb_vorbis_decode_memory(mem, int(len), &c, &r, output);
    if (channels) {
        *channels = unsigned(c);
    }
    if (sample_rate) {
        *sample_rate = unsigned(r);
    }
    return n;
}
