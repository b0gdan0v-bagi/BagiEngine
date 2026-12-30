#include "SDLEventsProvider.h"

#include <BECore/Clipboard/Clipboard.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/CursorCapture.h>
#include <BECore/Input/InputMap.h>
#include <BECore/Input/UIInput.h>
#include <BECore/Lifecycle/AppLifecycle.h>
#include <BECore/MainWindow/IMainWindow.h>
#ifdef __EMSCRIPTEN__
#include <BECore/Telemetry/Telemetry.h>
#endif
#include <BECore/Time/FrameDemand.h>
#include <BECore/UI/UIEnvironment.h>
#include <CoreSDL/SDLClipboard.h>
#include <CoreSDL/SDLWebTextInput.h>
#include <Events/SDLEvents.h>
#include <chrono>
#include <imgui.h>

namespace BECore {

    namespace {

        constexpr float kNeutralDensity = 1.0f;

        // SDL_gamepad.h suggests it: a stick at rest reports up to this much, which is not the person's input
        constexpr int kRestingStick = 8000;

        // The Play run mode has no ImGui context at all, and ImGui::GetIO() needs one.
        bool IsMouseCapturedByUI() {
            return ImGui::GetCurrentContext() != nullptr && ImGui::GetIO().WantCaptureMouse;
        }

        bool IsKeyboardCapturedByUI() {
            return ImGui::GetCurrentContext() != nullptr && ImGui::GetIO().WantCaptureKeyboard;
        }

        // A game that is paused, or not running because its scenes are edited, gets no input of the window: dropped here, never queued, so a click made then
        // does not fire later. The raw SDLEventWrapper is not affected (ImGui and the editor chords read it), nor is injected input (the control API).
        bool DropsGameInput() {
            return CoreManager::GetPlaySession().DropsGameInput();
        }

        bool MouseReachesGame() {
            return !DropsGameInput() && !IsMouseCapturedByUI();
        }

        bool KeyboardReachesGame() {
            return !DropsGameInput() && !IsKeyboardCapturedByUI();
        }

        /// Output pixels per window unit; read per event, since the window can move to a display of another density.
        float PixelDensity() {
            const IntrusivePtr<IMainWindow>& window = CoreManager::GetMainWindow();
            return window ? window->GetPixelDensity() : kNeutralDensity;
        }

        bool IsMainWindow(SDL_WindowID id) {
            const IntrusivePtr<IMainWindow>& window = CoreManager::GetMainWindow();
            return window && id != 0 && window->GetWindowId() == id;
        }

        // SDL reports the mouse in window units; the engine's input is in the pixels of the output.
        SDL_MouseButtonEvent InOutputPixels(SDL_MouseButtonEvent e) {
            const float density = PixelDensity();
            e.x *= density;
            e.y *= density;
            return e;
        }

        SDL_MouseMotionEvent InOutputPixels(SDL_MouseMotionEvent e) {
            const float density = PixelDensity();
            e.x *= density;
            e.y *= density;
            e.xrel *= density;
            e.yrel *= density;
            return e;
        }

        // The scroll amount (x, y) is not a position and stays as it is.
        SDL_MouseWheelEvent InOutputPixels(SDL_MouseWheelEvent e) {
            const float density = PixelDensity();
            e.mouse_x *= density;
            e.mouse_y *= density;
            return e;
        }

        // SDL sends the mouse event it synthesizes from the first finger (SDL_TOUCH_MOUSEID) just before that finger's own event, so a
        // "first finger event seen" latch would let the first tap through twice. While SDL sends finger events the synthesized ones
        // are the same touch again and are dropped; an application that disabled them keeps the mouse events as its only source.
        bool FingerEventsAreSent() {
            return SDL_EventEnabled(SDL_EVENT_FINGER_DOWN) && SDL_EventEnabled(SDL_EVENT_FINGER_MOTION) && SDL_EventEnabled(SDL_EVENT_FINGER_UP);
        }

        // SDL sends the app events of a phone to the watches while it pushes them and then may block the thread until the app returns: only
        // here can the engine act before that. SDL calls it on the main thread for these types (Android: from the pump of SDL_PollEvent)
        bool SDLCALL OnAppEvent(void* /*userdata*/, SDL_Event* event) {
            AppLifecycle& lifecycle = CoreManager::GetLifecycle();
            switch (event->type) {
                case SDL_EVENT_WILL_ENTER_BACKGROUND:
                case SDL_EVENT_DID_ENTER_BACKGROUND:
                case SDL_EVENT_TERMINATING:  // the game gets its chance to save; a second call does nothing
                    lifecycle.EnterBackground();
                    break;
                case SDL_EVENT_DID_ENTER_FOREGROUND:
                    lifecycle.EnterForeground();
                    break;
                case SDL_EVENT_LOW_MEMORY:
                    lifecycle.OnLowMemory();
                    break;
#ifdef __EMSCRIPTEN__
                // A hidden tab gets no frame and may be closed without a word, so the channel stores and posts here; the app is not told
                case SDL_EVENT_WINDOW_HIDDEN:
                    CoreManager::GetTelemetry().EnterBackground();
                    break;
                case SDL_EVENT_WINDOW_SHOWN:
                    CoreManager::GetTelemetry().EnterForeground();
                    break;
#endif
                default:
                    break;
            }
            return true;
        }

        /// A key or a gamepad is the person's input whoever takes it: the idle time of the decorative loops starts again (pointers say it in UIInput)
        void NoteDeviceInput() {
            CoreManager::GetFrameDemand().NoteInput(std::chrono::steady_clock::now());
        }

        bool IsBackKey(const SDL_KeyboardEvent& key) {
            return key.key == SDLK_AC_BACK;
        }

        /// A release the gates keep from the game still reaches the held state, so nothing stays down
        void ReleaseMouseButton(uint8_t button, uint32_t which) {
            CoreManager::GetInputMap().SetMouseButton(button, which, false);
        }

        UITextInput& TextInput() {
            return CoreManager::GetUIInput().GetTextInput();
        }

        StringView TextOf(const char* text) {
            return StringView(text != nullptr ? text : "");
        }

        bool IsDuplicateOfFinger(SDL_MouseID which) {
            return which == SDL_TOUCH_MOUSEID && FingerEventsAreSent();
        }

        /// The cursor is captured and this device moves it: it points at nothing. A finger still points
        bool IsCaptured(SDL_MouseID which) {
            return !IsTouchPointer(which) && CoreManager::GetCursorCapture().IsInEffect();
        }

        SDL_MouseButtonEvent PointingAtNothing(SDL_MouseButtonEvent e) {
            e.x = kOffTheOutput;
            e.y = kOffTheOutput;
            return e;
        }

        SDL_MouseWheelEvent PointingAtNothing(SDL_MouseWheelEvent e) {
            e.mouse_x = kOffTheOutput;
            e.mouse_y = kOffTheOutput;
            return e;
        }

        // The position of a finger is normalized to the window; its output position is that times the window size (units) times the density
        struct FingerPlace {
            float x = 0.0f;
            float y = 0.0f;
            float dx = 0.0f;
            float dy = 0.0f;
        };

        Optional<FingerPlace> PlaceOf(const SDL_TouchFingerEvent& finger) {
            const IntrusivePtr<IMainWindow>& window = CoreManager::GetMainWindow();
            if (!window) {
                return std::nullopt;
            }
            const float scaleX = static_cast<float>(window->GetWidth()) * window->GetPixelDensity();
            const float scaleY = static_cast<float>(window->GetHeight()) * window->GetPixelDensity();
            return FingerPlace{finger.x * scaleX, finger.y * scaleY, finger.dx * scaleX, finger.dy * scaleY};
        }

        SDL_MouseMotionEvent MotionOf(const SDL_TouchFingerEvent& finger, uint32_t which, const FingerPlace& place, SDL_MouseButtonFlags state) {
            SDL_MouseMotionEvent motion{};
            motion.type = SDL_EVENT_MOUSE_MOTION;
            motion.timestamp = finger.timestamp;
            motion.windowID = finger.windowID;
            motion.which = which;
            motion.state = state;
            motion.x = place.x;
            motion.y = place.y;
            motion.xrel = place.dx;
            motion.yrel = place.dy;
            return motion;
        }

        SDL_MouseButtonEvent ButtonOf(const SDL_TouchFingerEvent& finger, uint32_t which, const FingerPlace& place, bool down) {
            SDL_MouseButtonEvent button{};
            button.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
            button.timestamp = finger.timestamp;
            button.windowID = finger.windowID;
            button.which = which;
            button.button = SDL_BUTTON_LEFT;
            button.down = down;
            button.clicks = 1;
            button.x = place.x;
            button.y = place.y;
            return button;
        }

    }  // namespace

    bool SDLEventsProvider::Initialize() {
        if (_isInitialized) {
            return true;
        }

#if defined(PLATFORM_ANDROID)
        // Without it SDL's activity hands Back to the system as well, which finishes the activity under the game; AppLifecycle::HandleBack quits
        // when no handler takes the press. SDL reads the hint at each press
        SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");
#endif
        if (!SDL_AddEventWatch(&OnAppEvent, nullptr)) {
            LOG_WARNING("SDL events: no watch for the app events ({}), background and low memory go unnoticed", SDL_GetError());
        }
        _frameWaiter.Attach();
        StartGamepads();
        _isInitialized = true;
        return true;
    }

    void SDLEventsProvider::Destroy() {
        if (_isInitialized) {
            LeaveRelativeMouseMode();
            SDL_RemoveEventWatch(&OnAppEvent, nullptr);
            _frameWaiter.Detach();
            StopGamepads();
        }
        _isInitialized = false;
        _wasCaptured = false;
        _deliveredPresses = 0;
        _capturePresses.clear();
        _fingers = FingerPointers();
    }

    void SDLEventsProvider::StartGamepads() {
        // No device without a screen, so such a run is the same with a pad plugged in; pushed events are handled anyway
        const IntrusivePtr<IMainWindow>& window = CoreManager::GetMainWindow();
        if (!window || window->IsHeadless()) {
            return;
        }
        _ownsGamepadSubsystem = SDL_InitSubSystem(SDL_INIT_GAMEPAD);
        if (!_ownsGamepadSubsystem) {
            LOG_WARNING("SDL events: no gamepads ({})", SDL_GetError());
        }
    }

    void SDLEventsProvider::StopGamepads() {
        if (!_ownsGamepadSubsystem) {
            return;
        }
        // SDL_Quit() of the window closes the pads itself, and a handle must not be closed after it
        if (SDL_WasInit(SDL_INIT_GAMEPAD) != 0) {
            for (SDL_Gamepad* const gamepad : _gamepads) {
                SDL_CloseGamepad(gamepad);
            }
            SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
        }
        _gamepads.clear();
        _ownsGamepadSubsystem = false;
    }

    void SDLEventsProvider::OpenGamepad(SDL_JoystickID id) {
        // SDL counts each open of one pad, so a second one here would keep it open after the close
        const bool isOpen = eastl::any_of(_gamepads.begin(), _gamepads.end(), [id](SDL_Gamepad* gamepad) { return SDL_GetGamepadID(gamepad) == id; });
        if (!_ownsGamepadSubsystem || isOpen) {
            return;
        }
        if (SDL_Gamepad* const gamepad = SDL_OpenGamepad(id)) {
            _gamepads.push_back(gamepad);
        } else {
            LOG_WARNING("SDL events: cannot open the gamepad {} ({})", id, SDL_GetError());
        }
    }

    void SDLEventsProvider::CloseGamepad(SDL_JoystickID id) {
        CoreManager::GetInputMap().RemoveGamepad(id);
        const auto it = eastl::find_if(_gamepads.begin(), _gamepads.end(), [id](SDL_Gamepad* gamepad) { return SDL_GetGamepadID(gamepad) == id; });
        if (it != _gamepads.end()) {
            SDL_CloseGamepad(*it);
            _gamepads.erase(it);
        }
    }

    void SDLEventsProvider::ProcessEvents() {
        if (!_isInitialized) {
            return;
        }

#ifdef __EMSCRIPTEN__
        // Before SDL's events: what was typed before a click of this frame belongs to the field the click may leave
        if (PollWebTextInput(TextInput(), KeyboardReachesGame())) {
            NoteDeviceInput();
        }
#endif

        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            ConvertSDLEvent(event);
        }
        ApplyCursorCapture();
    }

    void SDLEventsProvider::ConvertSDLEvent(const SDL_Event& sdlEvent) {
        SDLEvents::SDLEventWrapper::Emit(sdlEvent);

        switch (sdlEvent.type) {
            case SDL_EVENT_QUIT:
                CoreManager::GetLifecycle().RequestQuit();
                break;

            // The mouse goes to the engine's own UI first (UIInput) and reaches game code only when no UI consumed it,
            // and only when ImGui is not consuming it either and the game is not paused.
            // Editor: ViewportWidget re-emits with viewport-local coords when the image is hovered.
            // Play: no ImGui, the positions are the output pixels (window units times the pixel density).
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
                ConvertMouseButtonDown(sdlEvent.button);
                break;

            case SDL_EVENT_MOUSE_BUTTON_UP:
                ConvertMouseButtonUp(sdlEvent.button);
                break;

            case SDL_EVENT_MOUSE_MOTION:
                ConvertMouseMotion(sdlEvent.motion);
                break;

            case SDL_EVENT_MOUSE_WHEEL:
                if (IsCaptured(sdlEvent.wheel.which)) {
                    CoreManager::GetUIInput().DispatchMouseWheel(PointingAtNothing(sdlEvent.wheel));
                } else if (MouseReachesGame()) {
                    CoreManager::GetUIInput().DispatchMouseWheel(InOutputPixels(sdlEvent.wheel));
                }
                break;

            // A finger is a pointer of its own (FingerPointers) and takes the same road as the mouse, under the same gates.
            case SDL_EVENT_FINGER_DOWN:
            case SDL_EVENT_FINGER_MOTION:
            case SDL_EVENT_FINGER_UP:
            case SDL_EVENT_FINGER_CANCELED:
                ConvertFingerEvent(sdlEvent.tfinger, static_cast<SDL_EventType>(sdlEvent.type));
                break;

            // Back is the app's (AppLifecycle), whatever has the keyboard and whether the game is paused: a phone has no other way out
            case SDL_EVENT_KEY_DOWN:
                NoteDeviceInput();
                if (IsBackKey(sdlEvent.key)) {
                    if (!sdlEvent.key.repeat) {
                        CoreManager::GetLifecycle().HandleBack();
                    }
                    break;
                }
                if (KeyboardReachesGame()) {
                    CoreManager::GetInputMap().DispatchKeyDown(sdlEvent.key.scancode, sdlEvent.key.key, sdlEvent.key.mod, sdlEvent.key.repeat);
                    // A focused field takes the text of the paste too (it listens for the PasteEvent)
                    if (IsPasteShortcut(sdlEvent.key.key, sdlEvent.key.mod, sdlEvent.key.repeat)) {
                        CoreManager::GetClipboard().RequestPaste();  // answered by Clipboard::Update() after this frame's input
                    }
                }
                break;

            case SDL_EVENT_KEY_UP:
                NoteDeviceInput();
                if (!IsBackKey(sdlEvent.key)) {
                    if (KeyboardReachesGame()) {
                        CoreManager::GetInputMap().DispatchKeyUp(sdlEvent.key.scancode, sdlEvent.key.key, sdlEvent.key.mod);
                    } else {
                        CoreManager::GetInputMap().SetKey(sdlEvent.key.scancode, false);
                    }
                }
                break;

            // A phone's keyboard may send text and no key at all
            case SDL_EVENT_TEXT_INPUT:
                NoteDeviceInput();
                if (KeyboardReachesGame() && !TextInput().DispatchText(TextOf(sdlEvent.text.text))) {
                    SDLEvents::TextInputEvent::Emit(TextOf(sdlEvent.text.text));
                }
                break;

            // Only a text field shows a composition: game code has no event for it
            case SDL_EVENT_TEXT_EDITING:
                NoteDeviceInput();
                if (KeyboardReachesGame()) {
                    TextInput().DispatchTextEditing(TextOf(sdlEvent.edit.text));
                }
                break;

            // A pad is opened whatever the gates say, else one plugged in during a pause would stay mute
            case SDL_EVENT_GAMEPAD_ADDED:
                OpenGamepad(sdlEvent.gdevice.which);
                break;

            case SDL_EVENT_GAMEPAD_REMOVED:
                CloseGamepad(sdlEvent.gdevice.which);
                break;

            // A gamepad is gated by the pause and the editing only: ImGui's capture is about the keyboard and the mouse
            case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
                NoteDeviceInput();
                if (!DropsGameInput()) {
                    CoreManager::GetInputMap().SetGamepadButton(sdlEvent.gbutton.which, static_cast<SDL_GamepadButton>(sdlEvent.gbutton.button), true);
                }
                break;

            case SDL_EVENT_GAMEPAD_BUTTON_UP:
                CoreManager::GetInputMap().SetGamepadButton(sdlEvent.gbutton.which, static_cast<SDL_GamepadButton>(sdlEvent.gbutton.button), false);
                break;

            // Under the gate the axis rests in the map: SDL sends a motion only on a change, so a dropped one would leave the old deflection
            case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
                if (std::abs(sdlEvent.gaxis.value) > kRestingStick) {
                    NoteDeviceInput();
                }
                const float value = DropsGameInput() ? 0.0f : static_cast<float>(sdlEvent.gaxis.value) / SDL_JOYSTICK_AXIS_MAX;
                CoreManager::GetInputMap().SetGamepadAxis(sdlEvent.gaxis.which, static_cast<SDL_GamepadAxis>(sdlEvent.gaxis.axis), value);
                break;
            }

            // A window in the background holds no cursor; the request stays and the focus gives it back
            case SDL_EVENT_WINDOW_FOCUS_GAINED:
            case SDL_EVENT_WINDOW_FOCUS_LOST:
                CoreManager::GetCursorCapture().SetFocused(sdlEvent.type == SDL_EVENT_WINDOW_FOCUS_GAINED);
                [[fallthrough]];
            case SDL_EVENT_WINDOW_RESIZED:
            case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
            case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
            case SDL_EVENT_WINDOW_MOVED:
                SDLEvents::WindowEvent::Emit(sdlEvent.window);
                break;

            // SDL adds SDL_EVENT_QUIT to a close request only when no other visible window without a parent is left, and the platform windows
            // of ImGui are such windows: the close of the main window has to quit here
            case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
                SDLEvents::WindowEvent::Emit(sdlEvent.window);
                if (IsMainWindow(sdlEvent.window.windowID)) {
                    CoreManager::GetLifecycle().RequestQuit();
                }
                break;

            case SDL_EVENT_WINDOW_SAFE_AREA_CHANGED:
                SDLEvents::SafeAreaChangedEvent::Emit();
                break;

            // From the queue, not the watch: SDL sends them on the thread that renders, after the new context is current
            case SDL_EVENT_RENDER_TARGETS_RESET:
                SDLEvents::RenderDeviceResetEvent::Emit(true);
                break;

            case SDL_EVENT_RENDER_DEVICE_RESET:
                SDLEvents::RenderDeviceResetEvent::Emit(false);
                break;

            case SDL_EVENT_RENDER_DEVICE_LOST:
                LOG_ERROR("SDL events: the render device is lost for good, nothing draws any more");
                break;

            case SDL_EVENT_DISPLAY_ORIENTATION:
                SDLEvents::DisplayOrientationChangedEvent::Emit(sdlEvent.display.displayID, static_cast<SDL_DisplayOrientation>(sdlEvent.display.data1));
                break;

            default:
                break;
        }
    }

    void SDLEventsProvider::ConvertMouseButtonDown(const SDL_MouseButtonEvent& button) {
        const bool captured = IsCaptured(button.which);
        const bool reaches = captured || (MouseReachesGame() && !IsDuplicateOfFinger(button.which));
        if (!IsDuplicateOfFinger(button.which)) {
            const SDL_MouseButtonFlags bit = SDL_BUTTON_MASK(button.button);
            _deliveredPresses = reaches ? _deliveredPresses | bit : _deliveredPresses & ~bit;
        }
        if (const auto press = FindCapturePress(button); press != _capturePresses.end()) {
            _capturePresses.erase(press);
        }
        if (captured) {
            _capturePresses.push_back(CapturePress{button});
        }
        if (reaches) {
            CoreManager::GetUIInput().DispatchMouseButtonDown(captured ? PointingAtNothing(button) : InOutputPixels(button));
        }
    }

    // A duplicate of a finger releases too: the editor viewport presses with the id of the synthesized touch, and no other event releases that
    void SDLEventsProvider::ConvertMouseButtonUp(const SDL_MouseButtonEvent& button) {
        // The capture may have ended in this very pass
        ReleaseEndedCapturePresses();
        if (const auto press = FindCapturePress(button); press != _capturePresses.end()) {
            const bool released = press->released;
            _capturePresses.erase(press);
            if (released) {
                return;
            }
        }
        // Not every press was dispatched here: the editor viewport presses on its own while ImGui has the mouse, and that press is its to end
        const bool delivered = !IsDuplicateOfFinger(button.which) && (_deliveredPresses & SDL_BUTTON_MASK(button.button)) != 0;
        if (IsCaptured(button.which)) {
            // The click that captures in the editor is pressed before the capture: the game, which got no press, gets no release either
            if (delivered) {
                CoreManager::GetUIInput().DispatchMouseButtonUp(PointingAtNothing(button));
                return;
            }
        } else if (MouseReachesGame() && !IsDuplicateOfFinger(button.which)) {
            CoreManager::GetUIInput().DispatchMouseButtonUp(InOutputPixels(button));
            return;
        }
        if (delivered) {
            CoreManager::GetUIInput().CancelPress(button.which, button.button);
        }
        ReleaseMouseButton(button.button, button.which);
    }

    Vector<SDLEventsProvider::CapturePress>::iterator SDLEventsProvider::FindCapturePress(const SDL_MouseButtonEvent& button) {
        return eastl::find_if(_capturePresses.begin(), _capturePresses.end(), [&button](const CapturePress& press) { return press.down.which == button.which && press.down.button == button.button; });
    }

    void SDLEventsProvider::ReleaseEndedCapturePresses() {
        if (CoreManager::GetCursorCapture().IsInEffect()) {
            return;
        }
        // By index: app code hears the up and may bring events back into this provider
        for (size_t i = 0; i < _capturePresses.size(); ++i) {
            if (_capturePresses[i].released) {
                continue;
            }
            _capturePresses[i].released = true;
            SDL_MouseButtonEvent up = PointingAtNothing(_capturePresses[i].down);
            up.type = SDL_EVENT_MOUSE_BUTTON_UP;
            up.down = false;
            up.timestamp = SDL_GetTicksNS();
            CoreManager::GetUIInput().DispatchMouseButtonUp(up);
        }
    }

    // The movement is in window units, so the same movement of the hand turns the same whatever the pixel density
    void SDLEventsProvider::ConvertMouseMotion(const SDL_MouseMotionEvent& motion) {
        if (IsCaptured(motion.which)) {
            NoteDeviceInput();
            CoreManager::GetInputMap().AddMouseMovement(motion.xrel, motion.yrel);
            return;
        }
        if (!MouseReachesGame() || IsDuplicateOfFinger(motion.which)) {
            return;
        }
        if (!IsTouchPointer(motion.which)) {
            _hoveringMouse = motion.which;
        }
        const bool consumed = CoreManager::GetUIInput().DispatchMouseMotion(InOutputPixels(motion));
        // While a capture is asked for and not in effect the person has the cursor back, and the game's view stands
        if (!consumed && !IsTouchPointer(motion.which) && !CoreManager::GetCursorCapture().IsRequested()) {
            CoreManager::GetInputMap().AddMouseMovement(motion.xrel, motion.yrel);
        }
    }

    void SDLEventsProvider::ApplyCursorCapture() {
        ReleaseEndedCapturePresses();
        const bool inEffect = CoreManager::GetCursorCapture().IsInEffect();
        if (inEffect && !_wasCaptured) {
            // The cursor points at nothing from here on, so no element keeps the look of one under it
            CoreManager::GetUIInput().EndHover(_hoveringMouse);
        }
        _wasCaptured = inEffect;

        SDL_Window* const focused = inEffect ? SDL_GetKeyboardFocus() : nullptr;
        const SDL_WindowID wanted = focused != nullptr ? SDL_GetWindowID(focused) : 0;
        if (_relativeWindow != wanted) {
            LeaveRelativeMouseMode();
        }
        if (focused == nullptr) {
            return;
        }
        _relativeWindow = wanted;
        if (!SDL_GetWindowRelativeMouseMode(focused) && !SDL_SetWindowRelativeMouseMode(focused, true) && !_relativeModeFailed) {
            _relativeModeFailed = true;
            LOG_WARNING("SDL events: cannot capture the cursor ({})", SDL_GetError());
        }
    }

    void SDLEventsProvider::LeaveRelativeMouseMode() {
        if (_relativeWindow == 0) {
            return;
        }
        // A window that was destroyed since took its mode with it
        if (SDL_Window* const window = SDL_GetWindowFromID(_relativeWindow)) {
            SDL_SetWindowRelativeMouseMode(window, false);
        }
        _relativeWindow = 0;
    }

    void SDLEventsProvider::ConvertFingerEvent(const SDL_TouchFingerEvent& finger, SDL_EventType type) {
        if (!IsWindowFinger(finger)) {
            return;
        }
        const Optional<FingerPlace> place = PlaceOf(finger);
        if (!place) {
            return;
        }
        UIInput& input = CoreManager::GetUIInput();

        switch (type) {
            case SDL_EVENT_FINGER_DOWN: {
                // Whatever the gates say: the controls for a finger show from here on, at the next frame
                CoreManager::GetUIEnvironment().SetFingerSeen(true);
                CoreManager::GetFrameDemand().Request();
                if (!MouseReachesGame()) {
                    return;
                }
                const Optional<uint32_t> which = _fingers.Begin(finger.fingerID);
                if (!which) {
                    return;
                }
                // The arrival first, as SDL's own mouse emulation does it, so the target under the finger gets its enter
                input.DispatchMouseMotion(MotionOf(finger, *which, FingerPlace{place->x, place->y, 0.0f, 0.0f}, 0));
                input.DispatchMouseButtonDown(ButtonOf(finger, *which, *place, true));
                break;
            }

            case SDL_EVENT_FINGER_MOTION: {
                const Optional<uint32_t> which = _fingers.Find(finger.fingerID);
                if (which && MouseReachesGame()) {
                    input.DispatchMouseMotion(MotionOf(finger, *which, *place, SDL_BUTTON_LMASK));
                }
                break;
            }

            // A cancelled finger releases its press like an up, so no capture stays; the place is free in either case
            // even when the gates dropped the release (a pause that began while the finger was down)
            case SDL_EVENT_FINGER_UP:
            case SDL_EVENT_FINGER_CANCELED: {
                const Optional<uint32_t> which = _fingers.End(finger.fingerID);
                if (!which) {
                    return;
                }
                if (MouseReachesGame()) {
                    input.DispatchMouseButtonUp(ButtonOf(finger, *which, *place, false));
                } else {
                    // A finger with a place was pressed here
                    input.CancelPress(*which, SDL_BUTTON_LEFT);
                    ReleaseMouseButton(SDL_BUTTON_LEFT, *which);
                }
                // SDL sends no leave for a lifted finger, and its place is reused by the next one
                input.EndHover(*which);
                break;
            }

            default:
                break;
        }
    }

}  // namespace BECore
