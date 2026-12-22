#include "ProfilerToggle.h"

#include <BECore/Application/RunMode.h>

namespace BECore {

    bool IsProfilerToggle(SDL_Keycode key, SDL_Keymod mod, bool repeat) {
        return IsEngineChord(kProfilerToggleKey, key, mod, repeat);
    }

    bool IsProfilerExportChord(SDL_Keycode key, SDL_Keymod mod, bool repeat) {
        return IsEngineChord(kProfilerExportKey, key, mod, repeat);
    }

}  // namespace BECore
