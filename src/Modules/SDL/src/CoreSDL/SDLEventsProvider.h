#pragma once

#include <BECore/Input/FingerPointers.h>
#include <CoreSDL/SDLFrameWaiter.h>
#include <Events/IEventsProvider.h>
#include <SDL3/SDL.h>

namespace BECore {

    class SDLEventsProvider : public IEventsProvider {
    public:
        SDLEventsProvider() = default;
        ~SDLEventsProvider() override = default;

        bool Initialize() override;
        void Destroy() override;
        void ProcessEvents() override;

    private:
        bool _isInitialized = false;

        void ConvertSDLEvent(const SDL_Event& sdlEvent);
        void ConvertFingerEvent(const SDL_TouchFingerEvent& finger, SDL_EventType type);

        /// Starts SDL's gamepad subsystem for a window on a screen
        void StartGamepads();
        void StopGamepads();
        void OpenGamepad(SDL_JoystickID id);
        /// Releases what the pad held, opened by this provider or not
        void CloseGamepad(SDL_JoystickID id);

        FingerPointers _fingers;
        Vector<SDL_Gamepad*> _gamepads;  // the opened ones, each closed once
        bool _ownsGamepadSubsystem = false;
        SDLFrameWaiter _frameWaiter;  // the main loop waits on this queue while the provider is up
    };

}  // namespace BECore
