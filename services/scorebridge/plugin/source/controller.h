#pragma once

#include "bridge.h"
#include "params.h"
#include "shared.h"

#include "pluginterfaces/vst/ivstchannelcontextinfo.h"
#include "pluginterfaces/vst/ivstmidicontrollers.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "public.sdk/source/vst/vsteditcontroller.h"

#include <memory>

namespace scorebridge {

class Controller : public Steinberg::Vst::EditController, public Steinberg::Vst::ChannelContext::IInfoListener,
                   public Steinberg::Vst::IMidiMapping
{
public:
    static Steinberg::FUnknown* create(void*) { return static_cast<Steinberg::Vst::IEditController*>(new Controller); }

    Steinberg::tresult PLUGIN_API initialize(Steinberg::FUnknown* context) override;
    Steinberg::tresult PLUGIN_API terminate() override;
    Steinberg::tresult PLUGIN_API setComponentState(Steinberg::IBStream* state) override;
    Steinberg::tresult PLUGIN_API notify(Steinberg::Vst::IMessage* message) override;
    Steinberg::IPlugView* PLUGIN_API createView(Steinberg::FIDString name) override;
    Steinberg::tresult PLUGIN_API setChannelContextInfos(Steinberg::Vst::IAttributeList* list) override;
    //! No MIDI controller moves a parameter: the host's MIDI goes to the sound as it is (hosts that find no
    //! mapping may otherwise turn controllers into changes of parameter 0)
    Steinberg::tresult PLUGIN_API getMidiControllerAssignment(Steinberg::int32, Steinberg::int16, Steinberg::Vst::CtrlNumber,
                                                              Steinberg::Vst::ParamID&) override
    {
        return Steinberg::kResultFalse;
    }

    //! For the editor; null while the processor has not connected (or runs in another process)
    Bridge* bridge() const { return m_bridge.get(); }
    Shared* shared() const { return m_shared.get(); }

    OBJ_METHODS(Controller, EditController)
    DEFINE_INTERFACES
    DEF_INTERFACE(Steinberg::Vst::ChannelContext::IInfoListener)
    DEF_INTERFACE(Steinberg::Vst::IMidiMapping)
    END_DEFINE_INTERFACES(EditController)
    REFCOUNT_METHODS(EditController)

private:
    void showSyncId(int id);

    std::shared_ptr<Shared> m_shared;
    std::unique_ptr<Bridge> m_bridge;
    std::string m_trackName;
};

//! The editor (view_win.cpp, view_mac.mm; none on Linux)
Steinberg::IPlugView* createEditorView(Controller* controller);
}
