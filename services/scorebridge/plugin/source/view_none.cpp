// Linux (tests only): no editor; SCOREBRIDGE_AUTOSTART=1 starts MuseScore without one
#include "controller.h"

namespace scorebridge {
Steinberg::IPlugView* createEditorView(Controller*)
{
    return nullptr;
}
}
