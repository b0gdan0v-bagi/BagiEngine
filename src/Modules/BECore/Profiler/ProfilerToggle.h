#pragma once

#include <BECore/Types/Types.h>
#include <SDL3/SDL_keycode.h>
#include <SDL3/SDL_touch.h>
#include <cstdint>

namespace BECore {

    /// The profiler's views exist in a build with the editor or the profiler, not in a plain Release
    inline constexpr bool kProfilerViewsBuilt = BE_WITH_EDITOR != 0 || BE_PROFILER != 0;

    /// The stats build (ENGINE_PROFILER_STATS): the profiler is on in a Release build so that a shipped page or executable can show the overlay
    inline constexpr bool kProfilerStatsBuild = BE_PROFILER_STATS != 0;

    /// The chord that shows and hides the profiler's views: Ctrl+Shift+P (left or right Ctrl and Shift; the overlay in Play mode,
    /// the Profiler panel in the editor). Read from the raw SDL event like Ctrl+Shift+E (RunMode.h), so it also works over a text field,
    /// and ignored with it where the developer chords are off (WidgetManager::AllowsDeveloperChords).
    inline constexpr SDL_Keycode kProfilerToggleKey = SDLK_P;

    /// True for the key-down of the chord (@p key and @p mod as in SDL_KeyboardEvent) that is not a key repeat; Alt or the GUI key
    /// held makes it another shortcut
    bool IsProfilerToggle(SDL_Keycode key, SDL_Keymod mod, bool repeat);

    /// The chord that saves the ring's last seconds as a trace while the Play mode overlay is shown: Ctrl+Shift+T, the modifier rules of the toggle
    inline constexpr SDL_Keycode kProfilerExportKey = SDLK_T;

    bool IsProfilerExportChord(SDL_Keycode key, SDL_Keymod mod, bool repeat);

    /// The fingers that show and hide the profiler's views on a touch screen, which has no keyboard for the chord
    inline constexpr uint32_t kProfilerToggleFingers = 3;

    /**
     * @brief The touch form of the toggle: true once when the fingers down at the same time reach kProfilerToggleFingers, then not again
     * until every finger is up. Pure (fed with the ids of SDL's finger events), so a test needs no screen
     */
    class ProfilerTouchToggle {
    public:
        /// A finger came down; true when it completes the gesture
        bool OnFingerDown(SDL_FingerID finger);

        /// A finger went up or was cancelled
        void OnFingerUp(SDL_FingerID finger);

    private:
        /// A finger past the gesture's count is not kept: the gesture is done by then
        Array<SDL_FingerID, kProfilerToggleFingers> _down{};
        uint32_t _count = 0;
        bool _fired = false;
    };

}  // namespace BECore
