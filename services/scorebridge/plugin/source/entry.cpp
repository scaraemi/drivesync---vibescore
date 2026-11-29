#include "controller.h"
#include "params.h"
#include "processor.h"
#include "version.h"

#include "public.sdk/source/main/pluginfactory.h"

using namespace Steinberg;
using namespace Steinberg::Vst;

BEGIN_FACTORY_DEF(SCOREBRIDGE_VENDOR, SCOREBRIDGE_URL, "mailto:" SCOREBRIDGE_EMAIL)

DEF_CLASS2(INLINE_UID_FROM_FUID(scorebridge::kProcessorUid), PClassInfo::kManyInstances, kVstAudioEffectClass,
           SCOREBRIDGE_NAME, Vst::kDistributable, "Instrument|Synth", SCOREBRIDGE_VERSION, kVstVersionString,
           scorebridge::Processor::create)

DEF_CLASS2(INLINE_UID_FROM_FUID(scorebridge::kControllerUid), PClassInfo::kManyInstances, kVstComponentControllerClass,
           SCOREBRIDGE_NAME " Controller", 0, "", SCOREBRIDGE_VERSION, kVstVersionString,
           scorebridge::Controller::create)

END_FACTORY
