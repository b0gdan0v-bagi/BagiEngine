#include "ProfilerToggle.h"

#include <BECore/Application/RunMode.h>

namespace BECore {

    namespace {

        // The modifiers of the editor switch (Ctrl and Shift, no Alt or GUI key) on another key
        bool IsChord(SDL_Keycode expected, SDL_Keycode key, SDL_Keymod mod, bool repeat) {
            if (repeat || key != expected || (mod & kEditorToggleForbiddenMods) != 0) {
                return false;
            }
            for (const SDL_Keymod required : kEditorToggleRequiredMods) {
                if ((mod & required) == 0) {
                    return false;
                }
            }
            return true;
        }

    }  // namespace

    bool IsProfilerToggle(SDL_Keycode key, SDL_Keymod mod, bool repeat) {
        return IsChord(kProfilerToggleKey, key, mod, repeat);
    }

    bool IsProfilerExportChord(SDL_Keycode key, SDL_Keymod mod, bool repeat) {
        return IsChord(kProfilerExportKey, key, mod, repeat);
    }

    bool ProfilerTouchToggle::OnFingerDown(SDL_FingerID finger) {
        for (uint32_t index = 0; index < _count; ++index) {
            if (_down[index] == finger) {
                return false;
            }
        }
        if (_count < kProfilerToggleFingers) {
            _down[_count++] = finger;
        }
        if (_count == kProfilerToggleFingers && !_fired) {
            _fired = true;
            return true;
        }
        return false;
    }

    void ProfilerTouchToggle::OnFingerUp(SDL_FingerID finger) {
        for (uint32_t index = 0; index < _count; ++index) {
            if (_down[index] == finger) {
                _down[index] = _down[--_count];
                break;
            }
        }
        if (_count == 0) {
            _fired = false;
        }
    }

}  // namespace BECore
