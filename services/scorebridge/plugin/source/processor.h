#pragma once

#include "params.h"
#include "player.h"
#include "shared.h"
#include "synth.h"

#include "pluginterfaces/vst/ivstevents.h"
#include "public.sdk/source/vst/vstaudioeffect.h"

#include <array>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

namespace scorebridge {

class Processor : public Steinberg::Vst::AudioEffect
{
public:
    Processor();
    ~Processor() override;
    static Steinberg::FUnknown* create(void*) { return static_cast<Steinberg::Vst::IAudioProcessor*>(new Processor); }

    Steinberg::tresult PLUGIN_API initialize(Steinberg::FUnknown* context) override;
    Steinberg::tresult PLUGIN_API terminate() override;
    Steinberg::tresult PLUGIN_API connect(Steinberg::Vst::IConnectionPoint* other) override;
    Steinberg::tresult PLUGIN_API setBusArrangements(Steinberg::Vst::SpeakerArrangement* inputs, Steinberg::int32 numIns,
                                                     Steinberg::Vst::SpeakerArrangement* outputs,
                                                     Steinberg::int32 numOuts) override;
    Steinberg::tresult PLUGIN_API canProcessSampleSize(Steinberg::int32 symbolicSampleSize) override;
    Steinberg::tresult PLUGIN_API setupProcessing(Steinberg::Vst::ProcessSetup& setup) override;
    Steinberg::tresult PLUGIN_API setActive(Steinberg::TBool state) override;
    Steinberg::tresult PLUGIN_API process(Steinberg::Vst::ProcessData& data) override;
    Steinberg::tresult PLUGIN_API setState(Steinberg::IBStream* state) override;
    Steinberg::tresult PLUGIN_API getState(Steinberg::IBStream* state) override;
    Steinberg::uint32 PLUGIN_API getTailSamples() override { return Steinberg::Vst::kInfiniteTail; }

    // The events of one block, in sample order: the score's (Player), then merged with the host's input
    struct Midi {
        int offset;
        uint8_t channel, status, d1, d2;
        bool fromScore;
    };

private:
    class Collector;
    void loaderLoop();
    void requestSynth();
    void dispatch(const Midi& m, Steinberg::Vst::IEventList* out, bool live);
    uint8_t scoreChannelOf(uint8_t key, double tick, uint8_t fallback) const;

    std::shared_ptr<Shared> m_shared;
    Player m_player;
    std::shared_ptr<const Sequence> m_seq;
    Handover<Synth> m_synths;
    std::shared_ptr<Synth> m_synth;

    std::array<std::atomic<double>, kNumParams> m_params;
    int m_transpose = 0;
    int m_source = kSourceScore;
    uint8_t m_liveChannel[16][128] = {};   // where a note of the host went, for its note off
    double m_rate = 44100;
    bool m_freeRun = false;
    int64_t m_freeRunSamples = 0;   // the clock of a host without transport
    std::vector<float> m_left, m_right;
    std::vector<Midi> m_score, m_merged;

    // The worker: loads SoundFonts, frees what the audio thread gave back
    std::thread m_loader;
    std::mutex m_loaderMutex;
    std::condition_variable m_loaderCv;
    bool m_quit = false;
    bool m_wantSynth = false;
    double m_wantRate = 0;
    std::string m_loadedPath;   // what the newest synth has (hosts call setupProcessing again and again)
    double m_loadedRate = 0;
};
}
