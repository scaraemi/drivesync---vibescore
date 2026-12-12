// The sound: FluidSynth (MuseScore's copy, 2.3.3) with a SoundFont, by default MuseScore's "MS Basic".
// A Synth is made on a worker thread (loading a SoundFont takes seconds) and then used by the audio thread only.
#pragma once

#include <memory>
#include <string>

struct _fluid_synth_t;
struct _fluid_hashtable_t;

namespace scorebridge {

class Synth
{
public:
    //! Loads the SoundFont: slow, never on the audio thread. Null with the reason in error.
    static std::unique_ptr<Synth> create(const std::string& soundFont, double sampleRate, int channels, std::string* error);
    ~Synth();   // never on the audio thread either

    void midi(int channel, int status, int d1, int d2);
    void render(float* left, float* right, int frames);
    //! Not while it plays (setupProcessing): no SoundFont to load again
    void setSampleRate(double rate);
    void allSoundsOff();
    //! Silence, with the reverb and the chorus emptied
    void reset();

    const std::string& soundFont() const { return m_soundFont; }
    double sampleRate() const { return m_rate; }

private:
    Synth() = default;
    void setupDrums();
    _fluid_hashtable_t* m_settings = nullptr;   // fluid_settings_t
    _fluid_synth_t* m_synth = nullptr;
    std::string m_soundFont;
    double m_rate = 0;
    int m_channels = 0;
};

//! The SoundFont to use when none was chosen: MuseScore's own, found through the file MuseScore's DAW mode writes
//! (see config.h), then in the usual install places. Empty if none.
std::string defaultSoundFont();
}
