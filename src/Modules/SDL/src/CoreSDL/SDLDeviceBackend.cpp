#include "SDLDeviceBackend.h"

#include <Events/ApplicationEvents.h>
#include <SDL3/SDL.h>

namespace BECore {

    namespace {

        constexpr float kMillisecondsPerSecond = 1000.0f;

    }  // namespace

    SDLDeviceBackend::SDLDeviceBackend(bool windowSeen) : _windowSeen(windowSeen) {
        Subscribe<ApplicationEvents::ApplicationCleanUpEvent, &SDLDeviceBackend::Close>(this);
    }

    SDLDeviceBackend::~SDLDeviceBackend() {
        Close();
    }

    bool SDLDeviceBackend::EnsureHaptic() {
        if (_haptic != nullptr || _tried) {
            return _haptic != nullptr;
        }
        _tried = true;
        if (!SDL_InitSubSystem(SDL_INIT_HAPTIC)) {
            LOG_INFO("Device: no haptic subsystem ({}), nothing vibrates", SDL_GetError());
            return false;
        }
        _subsystem = true;
        int count = 0;
        SDL_HapticID* ids = SDL_GetHaptics(&count);
        if (ids != nullptr && count > 0) {
            _haptic = SDL_OpenHaptic(ids[0]);
        }
        SDL_free(ids);
        if (_haptic == nullptr) {
            LOG_INFO("Device: nothing vibrates on this device");
            return false;
        }
        if (!SDL_InitHapticRumble(_haptic)) {
            LOG_WARNING("Device: the haptic '{}' has no rumble: {}", SDL_GetHapticName(_haptic), SDL_GetError());
            SDL_CloseHaptic(_haptic);
            _haptic = nullptr;
            return false;
        }
        LOG_INFO("Device: vibration through '{}'", SDL_GetHapticName(_haptic));
        return true;
    }

    bool SDLDeviceBackend::CanVibrate() {
        return EnsureHaptic();
    }

    bool SDLDeviceBackend::Vibrate(float seconds, float strength) {
        if (!EnsureHaptic()) {
            return false;
        }
        const auto milliseconds = static_cast<Uint32>(seconds * kMillisecondsPerSecond);
        if (!SDL_PlayHapticRumble(_haptic, strength, milliseconds)) {
            LOG_WARNING("Device: the vibration failed: {}", SDL_GetError());
            return false;
        }
        return true;
    }

    void SDLDeviceBackend::SetKeepScreenOn(bool keepOn) {
        // On Android SDL turns this into the window's FLAG_KEEP_SCREEN_ON
        const bool done = keepOn && _windowSeen ? SDL_DisableScreenSaver() : SDL_EnableScreenSaver();
        if (!done) {
            LOG_WARNING("Device: the screen setting failed: {}", SDL_GetError());
        }
    }

    void SDLDeviceBackend::Close() {
        if (_haptic != nullptr) {
            SDL_CloseHaptic(_haptic);
            _haptic = nullptr;
        }
        if (_subsystem) {
            SDL_QuitSubSystem(SDL_INIT_HAPTIC);
            _subsystem = false;
        }
    }

}  // namespace BECore
