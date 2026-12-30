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
        void ConvertMouseButtonDown(const SDL_MouseButtonEvent& button);
        void ConvertMouseButtonUp(const SDL_MouseButtonEvent& button);
        void ConvertMouseMotion(const SDL_MouseMotionEvent& motion);

        /// Sends the up of every press of a capture that is no longer in effect
        void ReleaseEndedCapturePresses();

        /// Makes the focused window hide and lock the cursor while the capture is in effect (`CursorCapture`)
        void ApplyCursorCapture();
        void LeaveRelativeMouseMode();

        /// Starts SDL's gamepad subsystem for a window on a screen
        void StartGamepads();
        void StopGamepads();
        void OpenGamepad(SDL_JoystickID id);
        /// Releases what the pad held, opened by this provider or not
        void CloseGamepad(SDL_JoystickID id);

        /// A press dispatched while the cursor was captured, until its physical release
        struct CapturePress {
            SDL_MouseButtonEvent down;
            bool released = false;  // the up is sent: the physical one is not heard
        };

        /// @return the press of that button of that mouse, else the end
        Vector<CapturePress>::iterator FindCapturePress(const SDL_MouseButtonEvent& button);

        FingerPointers _fingers;
        Vector<CapturePress> _capturePresses;
        Vector<SDL_Gamepad*> _gamepads;  // the opened ones, each closed once
        bool _ownsGamepadSubsystem = false;
        bool _wasCaptured = false;
        bool _relativeModeFailed = false;            // said once
        SDL_WindowID _relativeWindow = 0;            // the window put into relative mouse mode, 0: none
        SDL_MouseID _hoveringMouse = 0;              // of the last motion of a mouse or a pen that the UI saw
        SDL_MouseButtonFlags _deliveredPresses = 0;  // the buttons of a mouse or a pen whose last press was dispatched from here
        SDLFrameWaiter _frameWaiter;                 // the main loop waits on this queue while the provider is up
    };

}  // namespace BECore
