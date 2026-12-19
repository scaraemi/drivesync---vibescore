#include "processor.h"

#include "config.h"
#include "sync.h"
#include "version.h"

#include "base/source/fstreamer.h"
#include "pluginterfaces/vst/ivstmidicontrollers.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"
#include "pluginterfaces/vst/ivstprocesscontext.h"

#include <cstdlib>
#include <cstring>

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace scorebridge {

static const int32 kStateMagic = 0x31524253;   // "SBR1"
static const int32 kStateVersion = 2;   // 2: + the Sync ID
static const size_t kMaxEventsPerBlock = 8192;

//! Takes the Player's events into a preallocated list
class Processor::Collector : public Sink
{
public:
    Collector(std::vector<Midi>& out, bool notes) : m_out(out), m_notes(notes) { m_out.clear(); }
    void midi(int offset, uint8_t channel, uint8_t status, uint8_t d1, uint8_t d2) override
    {
        if (!m_notes && (status == 0x80 || status == 0x90 || status == 0xA0)) {
            return;   // the track's MIDI plays the notes: the score gives programs and controllers only
        }
        if (m_out.size() < m_out.capacity()) {
            m_out.push_back({ offset, channel, status, d1, d2, true });
        }
    }

private:
    std::vector<Midi>& m_out;
    bool m_notes;
};

Processor::Processor()
{
    setControllerClass(kControllerUid);
    for (uint32 i = 0; i < kNumParams; ++i) {
        m_params[i] = kDefaults[i];
    }
    for (int in = 0; in < 16; ++in) {
        for (int key = 0; key < 128; ++key) {
            m_liveChannel[in][key] = uint8_t(in);
        }
    }
    m_shared = Shared::create();
    m_shared->setSyncId(newSyncId());   // a plugin with a saved state gets its own back in setState
    // Tests: hosts without a transport of their own (pedalboard) report a stopped one
    const char* fr = std::getenv("SCOREBRIDGE_FREE_RUN");
    m_freeRun = fr && *fr == '1';
    m_score.reserve(kMaxEventsPerBlock);
    m_merged.reserve(kMaxEventsPerBlock * 2);
    m_loader = std::thread([this] { loaderLoop(); });
}

Processor::~Processor()
{
    {
        std::lock_guard<std::mutex> lock(m_loaderMutex);
        m_quit = true;
    }
    m_loaderCv.notify_all();
    if (m_loader.joinable()) {
        m_loader.join();
    }
    m_synth.reset();
    m_synths.collect();
}

tresult PLUGIN_API Processor::initialize(FUnknown* context)
{
    tresult r = AudioEffect::initialize(context);
    if (r != kResultOk) {
        return r;
    }
    addAudioOutput(STR16("Stereo Out"), SpeakerArr::kStereo);
    addEventInput(STR16("MIDI In"), 16);
    addEventOutput(STR16("MIDI Out"), 16);
    return kResultOk;
}

tresult PLUGIN_API Processor::terminate()
{
    return AudioEffect::terminate();
}

tresult PLUGIN_API Processor::connect(IConnectionPoint* other)
{
    tresult r = AudioEffect::connect(other);
    if (r == kResultOk) {
        // The controller finds the shared state by this id (both live in the host's process)
        if (IPtr<IMessage> msg = owned(allocateMessage())) {
            msg->setMessageID("scorebridge.shared");
            msg->getAttributes()->setInt("id", m_shared->id());
            sendMessage(msg);
        }
    }
    return r;
}

tresult PLUGIN_API Processor::setBusArrangements(SpeakerArrangement*, int32 numIns, SpeakerArrangement* outputs, int32 numOuts)
{
    if (numIns == 0 && numOuts == 1 && outputs[0] == SpeakerArr::kStereo) {
        return AudioEffect::setBusArrangements(nullptr, 0, outputs, numOuts);
    }
    return kResultFalse;
}

tresult PLUGIN_API Processor::canProcessSampleSize(int32 size)
{
    return size == kSample32 || size == kSample64 ? kResultTrue : kResultFalse;
}

tresult PLUGIN_API Processor::setupProcessing(ProcessSetup& setup)
{
    m_rate = setup.sampleRate > 0 ? setup.sampleRate : 44100;
    m_left.assign(size_t(std::max<int32>(setup.maxSamplesPerBlock, 1)), 0.f);
    m_right.assign(m_left.size(), 0.f);
    // A new sample rate does not load the SoundFont again (seconds): the synth that plays changes its rate
    if (m_synth) {
        m_synth->setSampleRate(m_rate);
        std::lock_guard<std::mutex> lock(m_loaderMutex);
        m_loadedRate = m_rate;
    }
    requestSynth();
    return AudioEffect::setupProcessing(setup);
}

tresult PLUGIN_API Processor::setActive(TBool state)
{
    if (state) {
        m_player.invalidate();
        m_freeRunSamples = 0;
    } else if (m_synth) {
        m_synth->reset();   // not processing now: the audio thread does not use it
        m_player.invalidate();
    }
    return AudioEffect::setActive(state);
}

void Processor::requestSynth()
{
    {
        std::lock_guard<std::mutex> lock(m_loaderMutex);
        m_wantSynth = true;
        m_wantRate = m_rate;
    }
    m_loaderCv.notify_all();
}

void Processor::loaderLoop()
{
    uint64_t soundFontRevision = m_shared->soundFontRevision();
    std::unique_lock<std::mutex> lock(m_loaderMutex);
    while (!m_quit) {
        m_loaderCv.wait_for(lock, std::chrono::milliseconds(300));
        if (m_quit) {
            break;
        }
        // What the audio thread gave back is freed here
        m_synths.collect();
        m_shared->sequences.collect();

        if (m_shared->soundFontRevision() != soundFontRevision) {
            soundFontRevision = m_shared->soundFontRevision();
            m_wantSynth = m_wantRate > 0;
        }
        if (!m_wantSynth) {
            continue;
        }
        m_wantSynth = false;
        const double rate = m_wantRate;
        lock.unlock();

        std::string path = m_shared->soundFont();
        if (path.empty() || !fileExists(path)) {
            path = defaultSoundFont();
        }
        lock.lock();
        if (path == m_loadedPath && rate == m_loadedRate) {
            continue;
        }
        lock.unlock();
        m_shared->setSoundStatus(path.empty() ? "" : "Caricamento dei suoni: " + fileName(path) + "…");
        std::string error;
        std::shared_ptr<Synth> synth(Synth::create(path, rate, kMaxChannels, &error).release());
        if (synth) {
            {
                std::lock_guard<std::mutex> relock(m_loaderMutex);
                if (m_wantRate != rate && m_wantRate > 0) {   // the host changed its rate meanwhile: no reload
                    synth->setSampleRate(m_wantRate);
                    m_wantSynth = false;
                }
                m_loadedPath = path;
                m_loadedRate = synth->sampleRate();
            }
            m_shared->setSoundStatus(fileName(path));
            m_synths.publish(std::move(synth));
        } else {
            m_shared->setSoundStatus(path.empty() ? "Nessun SoundFont: solo uscita MIDI (scegli «Suoni…»)"
                                                  : "Suoni non caricati: " + error);
        }
        lock.lock();
    }
}

void Processor::dispatch(const Midi& m, IEventList* out, bool live)
{
    uint8_t d1 = m.d1;
    const bool note = m.status == 0x80 || m.status == 0x90 || m.status == 0xA0;
    if (note && m.channel % 16 != 9 && m_transpose) {
        const int k = int(d1) + m_transpose;
        if (k < 0 || k > 127) {
            return;
        }
        d1 = uint8_t(k);
    }
    if (m_synth && m_params[kSound].load() >= 0.5) {
        m_synth->midi(m.channel, m.status, d1, m.d2);
    }
    if (!out || live || m_params[kMidiOut].load() < 0.5) {
        return;
    }
    Vst::Event e {};
    e.busIndex = 0;
    e.sampleOffset = m.offset;
    const int16 ch = int16(m.channel % 16);
    switch (m.status) {
    case 0x90:
        e.type = Vst::Event::kNoteOnEvent;
        e.noteOn.channel = ch;
        e.noteOn.pitch = d1;
        e.noteOn.velocity = float(m.d2) / 127.f;
        e.noteOn.noteId = -1;
        break;
    case 0x80:
        e.type = Vst::Event::kNoteOffEvent;
        e.noteOff.channel = ch;
        e.noteOff.pitch = d1;
        e.noteOff.velocity = 0;
        e.noteOff.noteId = -1;
        break;
    case 0xA0:
        e.type = Vst::Event::kPolyPressureEvent;
        e.polyPressure.channel = ch;
        e.polyPressure.pitch = d1;
        e.polyPressure.pressure = float(m.d2) / 127.f;
        e.polyPressure.noteId = -1;
        break;
    case 0xB0:
    case 0xC0:
    case 0xD0:
    case 0xE0:
        e.type = Vst::Event::kLegacyMIDICCOutEvent;
        e.midiCCOut.channel = int8(ch);
        e.midiCCOut.controlNumber = m.status == 0xB0 ? d1 : m.status == 0xC0 ? uint8(kCtrlProgramChange)
                                    : m.status == 0xD0 ? uint8(kAfterTouch) : uint8(kPitchBend);
        e.midiCCOut.value = int8(m.status == 0xB0 ? m.d2 : d1);
        e.midiCCOut.value2 = int8(m.status == 0xE0 ? m.d2 : 0);
        break;
    default:
        return;
    }
    out->addEvent(e);
}

uint8_t Processor::scoreChannelOf(uint8_t key, double tick, uint8_t fallback) const
{
    // The clip's notes are the score's: the same key at the same time tells the score's channel (the clip has
    // 16 channels or, in Ableton Live, only one; the score up to 128, each with its instrument)
    if (!m_seq) {
        return fallback;
    }
    const auto& ev = m_seq->events;
    const double tol = m_seq->division / 16.0;
    auto it = std::lower_bound(ev.begin(), ev.end(), tick - tol, [](const Event& e, double t) { return double(e.tick) < t; });
    int best = -1;
    double bestDist = tol + 1;
    for (; it != ev.end() && double(it->tick) <= tick + tol; ++it) {
        if (it->status == 0x90 && it->d1 == key && std::fabs(double(it->tick) - tick) < bestDist) {
            bestDist = std::fabs(double(it->tick) - tick);
            best = it->channel;
        }
    }
    return best >= 0 ? uint8_t(best) : fallback;
}

tresult PLUGIN_API Processor::process(ProcessData& data)
{
    // Parameters
    bool transposeChanged = false;
    if (IParameterChanges* changes = data.inputParameterChanges) {
        for (int32 i = 0; i < changes->getParameterCount(); ++i) {
            IParamValueQueue* q = changes->getParameterData(i);
            ParamValue value;
            int32 offset;
            if (q && q->getParameterId() < kNumParams && q->getParameterId() != kSyncId && q->getPointCount() > 0
                && q->getPoint(q->getPointCount() - 1, offset, value) == kResultTrue) {
                m_params[q->getParameterId()] = value;
            }
        }
    }
    const int transpose = transposeSemis(m_params[kTranspose].load());
    if (transpose != m_transpose) {
        transposeChanged = true;
    }
    const int source = sourceOf(m_params[kSource].load());
    if (source != m_source) {
        m_source = source;
        transposeChanged = true;   // the same: what sounds stops, the state is set again where it plays
    }

    // A new score or a new synth from the other threads
    if (m_shared->sequences.take(m_seq)) {
        m_player.setSequence(m_seq);
    }
    if (m_synths.take(m_synth)) {
        m_player.invalidate();   // the new synth gets the programs and controllers where it starts
    }
    if (transposeChanged) {
        if (m_synth) {
            m_synth->allSoundsOff();
        }
        m_player.invalidate();
    }

    const int32 frames = data.numSamples;
    if (frames <= 0) {
        return kResultOk;
    }
    if (int32(m_left.size()) < frames) {   // a host that ignores maxSamplesPerBlock
        m_left.resize(size_t(frames));
        m_right.resize(size_t(frames));
    }

    // The clock: the DAW's musical position when it has one; otherwise its time with the score's tempo; a host
    // without any transport (a plain player) gets a clock that runs from activation
    const ProcessContext* ctx = m_freeRun ? nullptr : data.processContext;
    const int division = m_seq ? m_seq->division : 480;
    bool playing = true;
    double startTick = 0, ticksPerSample = 0;
    if (ctx && (ctx->state & ProcessContext::kProjectTimeMusicValid) && (ctx->state & ProcessContext::kTempoValid)
        && ctx->tempo > 0) {
        playing = (ctx->state & ProcessContext::kPlaying) != 0;
        startTick = ctx->projectTimeMusic * division;
        ticksPerSample = ctx->tempo / 60.0 * division / m_rate;
    } else {
        double seconds;
        if (ctx) {
            playing = (ctx->state & ProcessContext::kPlaying) != 0;
            seconds = double(ctx->projectTimeSamples) / m_rate;
        } else {
            seconds = double(m_freeRunSamples) / m_rate;
            m_freeRunSamples += frames;
        }
        if (m_seq) {
            startTick = m_seq->secondsToTick(seconds);
            ticksPerSample = (m_seq->secondsToTick(seconds + frames / m_rate) - startTick) / frames;
        } else {
            startTick = seconds * 2.0 * division;   // 120 BPM
            ticksPerSample = 2.0 * division / m_rate;
        }
    }

    // Before the transposition changes: the notes that sound end with the old one
    Collector collect(m_score, m_source == kSourceScore);
    if (transposeChanged && data.outputEvents && m_params[kMidiOut].load() >= 0.5) {
        for (uint8_t ch = 0; ch < 16; ++ch) {
            Midi off { 0, ch, 0xB0, kCtrlAllNotesOff, 0, true };
            dispatch(off, data.outputEvents, false);
        }
    }
    m_transpose = transpose;
    m_player.process(playing, startTick, ticksPerSample, frames, collect);
    m_shared->playing = m_player.isPlaying();
    m_shared->tick = playing ? startTick : m_shared->tick.load();

    // Merge the score's events with the host's (both in sample order)
    m_merged.clear();
    IEventList* in = data.inputEvents;
    const int32 nin = in ? in->getEventCount() : 0;
    size_t si = 0;
    int32 ii = 0;
    Vst::Event e {};
    auto nextLive = [&](Midi& m) -> bool {
        while (ii < nin) {
            if (in->getEvent(ii++, e) != kResultOk) {
                continue;
            }
            const int off = std::clamp(e.sampleOffset, 0, frames - 1);
                    switch (e.type) {
            case Vst::Event::kNoteOnEvent: {
                const uint8_t in = uint8_t(e.noteOn.channel & 15), key = uint8_t(e.noteOn.pitch & 127);
                uint8_t ch = in;
                if (m_source == kSourceTrack && playing) {
                    ch = scoreChannelOf(key, startTick + off * ticksPerSample, in);
                }
                m_liveChannel[in][key] = ch;
                m = { off, ch, 0x90, key, uint8_t(std::clamp(int(e.noteOn.velocity * 127.f + 0.5f), 1, 127)), false };
                return true;
            }
            case Vst::Event::kNoteOffEvent: {
                const uint8_t in = uint8_t(e.noteOff.channel & 15), key = uint8_t(e.noteOff.pitch & 127);
                m = { off, m_liveChannel[in][key], 0x80, key, 0, false };
                m_liveChannel[in][key] = in;
                return true;
            }
            default:
                break;
            }
        }
        return false;
    };
    Midi live {};
    bool haveLive = nextLive(live);
    while ((si < m_score.size() || haveLive) && m_merged.size() < m_merged.capacity()) {
        if (haveLive && (si >= m_score.size() || live.offset < m_score[si].offset)) {
            m_merged.push_back(live);
            haveLive = nextLive(live);
        } else {
            m_merged.push_back(m_score[si++]);
        }
    }

    // Render between events, each on its own sample
    const float gain = float(std::pow(10.0, volumeDb(m_params[kVolume].load()) / 20.0));
    const bool sound = m_synth && m_params[kSound].load() >= 0.5;
    int32 pos = 0;
    for (size_t i = 0; i <= m_merged.size(); ++i) {
        const int32 at = i < m_merged.size() ? std::clamp(m_merged[i].offset, pos, frames) : frames;
        if (at > pos) {
            if (sound) {
                m_synth->render(m_left.data() + pos, m_right.data() + pos, at - pos);
            } else {
                std::fill(m_left.begin() + pos, m_left.begin() + at, 0.f);
                std::fill(m_right.begin() + pos, m_right.begin() + at, 0.f);
            }
            pos = at;
        }
        if (i < m_merged.size()) {
            dispatch(m_merged[i], data.outputEvents, !m_merged[i].fromScore);
        }
    }

    if (data.numOutputs < 1 || data.outputs[0].numChannels < 2) {
        return kResultOk;
    }
    AudioBusBuffers& out = data.outputs[0];
    bool silent = true;
    for (int32 n = 0; n < frames; ++n) {
        m_left[size_t(n)] *= gain;
        m_right[size_t(n)] *= gain;
        silent = silent && m_left[size_t(n)] == 0.f && m_right[size_t(n)] == 0.f;
    }
    if (data.symbolicSampleSize == kSample64) {
        for (int32 n = 0; n < frames; ++n) {
            out.channelBuffers64[0][n] = m_left[size_t(n)];
            out.channelBuffers64[1][n] = m_right[size_t(n)];
        }
    } else {
        std::memcpy(out.channelBuffers32[0], m_left.data(), sizeof(float) * size_t(frames));
        std::memcpy(out.channelBuffers32[1], m_right.data(), sizeof(float) * size_t(frames));
    }
    out.silenceFlags = silent ? 0x3 : 0;
    return kResultOk;
}

namespace {
bool readBlob(IBStreamer& s, std::string& out)
{
    int32 n = 0;
    if (!s.readInt32(n) || n < 0) {
        return false;
    }
    out.resize(size_t(n));
    return n == 0 || s.readRaw(out.data(), n) == n;
}

void writeBlob(IBStreamer& s, const std::string& data)
{
    s.writeInt32(int32(data.size()));
    if (!data.empty()) {
        s.writeRaw(data.data(), int32(data.size()));
    }
}
}

tresult PLUGIN_API Processor::setState(IBStream* state)
{
    IBStreamer s(state, kLittleEndian);
    int32 magic = 0, version = 0, n = 0;
    if (!s.readInt32(magic) || magic != kStateMagic || !s.readInt32(version) || version < 1 || !s.readInt32(n)) {
        return kResultFalse;
    }
    for (int32 i = 0; i < n; ++i) {
        double v = 0;
        if (!s.readDouble(v)) {
            return kResultFalse;
        }
        if (i < kNumParams && i != kSyncId) {
            m_params[size_t(i)] = std::clamp(v, 0.0, 1.0);
        }
    }
    std::string soundFont, mscz, smf;
    if (!readBlob(s, soundFont) || !readBlob(s, mscz) || !readBlob(s, smf)) {
        return kResultFalse;
    }
    int32 syncId = 0;
    if (version >= 2 && s.readInt32(syncId) && syncId > 0 && syncId < kSyncIdRange) {
        m_shared->setSyncId(syncId);   // before the MIDI: its files go under this id
    }
    m_shared->setSoundFont(soundFont);
    m_shared->setScore(std::move(mscz));
    m_shared->setMidi(std::move(smf));
    return kResultOk;
}

tresult PLUGIN_API Processor::getState(IBStream* state)
{
    IBStreamer s(state, kLittleEndian);
    s.writeInt32(kStateMagic);
    s.writeInt32(kStateVersion);
    s.writeInt32(kNumParams);
    for (const auto& v : m_params) {
        s.writeDouble(v.load());
    }
    writeBlob(s, m_shared->soundFont());
    writeBlob(s, m_shared->score());
    writeBlob(s, m_shared->midi());
    s.writeInt32(m_shared->syncId());
    return kResultOk;
}
}
