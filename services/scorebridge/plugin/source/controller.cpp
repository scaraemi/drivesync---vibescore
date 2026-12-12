#include "controller.h"

#include "sync.h"

#include "base/source/fstreamer.h"
#include "pluginterfaces/base/ustring.h"
#include "pluginterfaces/vst/ivstmessage.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace scorebridge {
namespace {
class VolumeParameter : public Parameter
{
public:
    VolumeParameter() : Parameter(STR16("Volume"), kVolume, STR16("dB"), kDefaults[kVolume], 0, ParameterInfo::kCanAutomate) {}
    void toString(ParamValue v, String128 out) const override
    {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%.1f", volumeDb(v));
        UString(out, 128).fromAscii(buf);
    }
    bool fromString(const TChar* in, ParamValue& v) const override
    {
        char buf[32] = {};
        UString(const_cast<TChar*>(in), 32).toAscii(buf, 32);
        double db = 0;
        if (std::sscanf(buf, "%lf", &db) != 1) {
            return false;
        }
        v = volumeNorm(db);
        return true;
    }
    ParamValue toPlain(ParamValue v) const override { return volumeDb(v); }
    ParamValue toNormalized(ParamValue p) const override { return volumeNorm(p); }
};

class TransposeParameter : public Parameter
{
public:
    TransposeParameter()
        : Parameter(STR16("Transpose"), kTranspose, STR16("st"), kDefaults[kTranspose], 48, ParameterInfo::kCanAutomate) {}
    void toString(ParamValue v, String128 out) const override
    {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%+d", transposeSemis(v));
        UString(out, 128).fromAscii(buf);
    }
    bool fromString(const TChar* in, ParamValue& v) const override
    {
        char buf[32] = {};
        UString(const_cast<TChar*>(in), 32).toAscii(buf, 32);
        int s = 0;
        if (std::sscanf(buf, "%d", &s) != 1) {
            return false;
        }
        v = std::clamp((s + 24) / 48.0, 0.0, 1.0);
        return true;
    }
    ParamValue toPlain(ParamValue v) const override { return transposeSemis(v); }
    ParamValue toNormalized(ParamValue p) const override { return std::clamp((p + 24) / 48.0, 0.0, 1.0); }
};

std::string utf8(const TChar* s)
{
    std::string out;
    for (; s && *s; ++s) {
        uint32_t c = uint16_t(*s);
        if (c >= 0xD800 && c < 0xDC00 && s[1] >= 0xDC00 && s[1] < 0xE000) {
            c = 0x10000 + ((c - 0xD800) << 10) + (uint16_t(s[1]) - 0xDC00);
            ++s;
        }
        if (c < 0x80) {
            out += char(c);
        } else if (c < 0x800) {
            out += char(0xC0 | c >> 6);
            out += char(0x80 | (c & 0x3F));
        } else if (c < 0x10000) {
            out += char(0xE0 | c >> 12);
            out += char(0x80 | ((c >> 6) & 0x3F));
            out += char(0x80 | (c & 0x3F));
        } else {
            out += char(0xF0 | c >> 18);
            out += char(0x80 | ((c >> 12) & 0x3F));
            out += char(0x80 | ((c >> 6) & 0x3F));
            out += char(0x80 | (c & 0x3F));
        }
    }
    return out;
}
}

tresult PLUGIN_API Controller::initialize(FUnknown* context)
{
    tresult r = EditController::initialize(context);
    if (r != kResultOk) {
        return r;
    }
    parameters.addParameter(new VolumeParameter);
    parameters.addParameter(STR16("Sound"), nullptr, 1, kDefaults[kSound], ParameterInfo::kCanAutomate, kSound);
    parameters.addParameter(STR16("MIDI out"), nullptr, 1, kDefaults[kMidiOut], ParameterInfo::kCanAutomate, kMidiOut);
    parameters.addParameter(new TransposeParameter);
    // For the DAW scripts (daw/): which sync file is this plugin's. Set by the plugin; not automatable.
    parameters.addParameter(STR16("Sync ID"), nullptr, 0, 0, ParameterInfo::kNoFlags, kSyncId);
    auto* source = new StringListParameter(STR16("Source"), kSource, nullptr, ParameterInfo::kCanAutomate | ParameterInfo::kIsList);
    source->appendString(STR16("Score"));
    source->appendString(STR16("Track MIDI"));
    parameters.addParameter(source);
    parameters.addParameter(STR16("Tempo to DAW"), nullptr, 1, kDefaults[kTempoToDaw], ParameterInfo::kCanAutomate, kTempoToDaw);
    return kResultOk;
}

tresult PLUGIN_API Controller::terminate()
{
    m_bridge.reset();   // MuseScore quits
    m_shared.reset();
    return EditController::terminate();
}

tresult PLUGIN_API Controller::setComponentState(IBStream* state)
{
    // Tests: MuseScore (or a stand-in) starts without an editor, once the host gave the plugin its state
    if (const char* a = std::getenv("SCOREBRIDGE_AUTOSTART"); a && *a == '1' && m_bridge && !m_shared->score().empty()) {
        m_bridge->open(0);
    }
    IBStreamer s(state, kLittleEndian);
    int32 magic = 0, version = 0, n = 0;
    if (!s.readInt32(magic) || !s.readInt32(version) || !s.readInt32(n)) {
        return kResultFalse;
    }
    for (int32 i = 0; i < n; ++i) {
        double v = 0;
        if (!s.readDouble(v)) {
            return kResultFalse;
        }
        if (i < kNumParams && i != kSyncId) {
            setParamNormalized(ParamID(i), v);
        }
    }
    // The Sync ID is after the three blobs (processor.cpp)
    int32 syncId = 0;
    for (int b = 0; b < 3; ++b) {
        int32 len = 0;
        if (!s.readInt32(len) || len < 0 || s.seek(len, kSeekCurrent) < 0) {
            return kResultOk;
        }
    }
    if (version >= 2 && s.readInt32(syncId) && syncId > 0) {
        showSyncId(syncId);
    }
    return kResultOk;
}

void Controller::showSyncId(int id)
{
    if (getParamNormalized(kSyncId) != double(id) / kSyncIdRange) {
        setParamNormalized(kSyncId, double(id) / kSyncIdRange);
        if (componentHandler) {
            componentHandler->restartComponent(kParamValuesChanged);
        }
    }
}

tresult PLUGIN_API Controller::notify(IMessage* message)
{
    if (message && std::strcmp(message->getMessageID(), "scorebridge.shared") == 0) {
        int64 id = 0;
        if (message->getAttributes()->getInt("id", id) == kResultOk && !m_shared) {
            m_shared = Shared::find(id);
            if (m_shared) {
                showSyncId(m_shared->syncId());
                if (!m_trackName.empty()) {
                    m_shared->setTrackName(m_trackName);
                }
                m_bridge = std::make_unique<Bridge>(m_shared);
                if (!m_trackName.empty()) {
                    m_bridge->setTrackName(m_trackName);
                }
            }
        }
        return kResultOk;
    }
    return EditController::notify(message);
}

IPlugView* PLUGIN_API Controller::createView(FIDString name)
{
    if (name && std::strcmp(name, ViewType::kEditor) == 0) {
        return createEditorView(this);
    }
    return nullptr;
}

tresult PLUGIN_API Controller::setChannelContextInfos(IAttributeList* list)
{
    if (!list) {
        return kResultFalse;
    }
    String128 name {};
    if (list->getString(ChannelContext::kChannelNameKey, name, sizeof(name)) == kResultTrue) {
        m_trackName = utf8(name);
        if (m_bridge) {
            m_bridge->setTrackName(m_trackName);
        }
        if (m_shared) {
            m_shared->setTrackName(m_trackName);
        }
    }
    return kResultTrue;
}
}
