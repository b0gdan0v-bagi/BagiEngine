#pragma once

#include <BECore/Types/Types.h>
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_keycode.h>
#include <SDL3/SDL_scancode.h>

namespace BECore {

    class IUIInputHandler;

    /**
     * @brief Sees the input at the doors of UIInput, UITextInput and InputMap, without taking any of it (`Input/CLAUDE.md`, "Watching the input").
     *
     * Every door calls its observer at once, on the main thread, before the input does anything, so a press that changes the screen is seen as the person saw it.
     * Who feeds a door is not told: an observer that wants a person's input only asks ControlService::IsInCall().
     */
    class IInputObserver {
    public:
        virtual ~IInputObserver() = default;

        /// A press, before any handler sees it
        virtual void OnPointerPressing(const SDL_MouseButtonEvent& /*event*/) {}
        /// The same press once the handlers have answered: @p taker is the one that took it, null when none did; an identity to compare, it may be gone
        virtual void OnPointerPressed(const SDL_MouseButtonEvent& /*event*/, const IUIInputHandler* /*taker*/) {}
        virtual void OnPointerReleasing(const SDL_MouseButtonEvent& /*event*/) {}
        virtual void OnPointerMoving(const SDL_MouseMotionEvent& /*event*/) {}
        virtual void OnWheelTurned(const SDL_MouseWheelEvent& /*event*/) {}

        /// A key that no text field took, from the keyboard of the machine (InputSource::Device)
        virtual void OnKeyDown(SDL_Scancode /*scancode*/, bool /*repeat*/) {}
        virtual void OnKeyUp(SDL_Scancode /*scancode*/) {}

        /// Text typed or pasted into the field that holds the focus
        virtual void OnTextTyped(StringView /*utf8*/) {}
        /// A key that went to the field that holds the focus, repeats included
        virtual void OnTextKey(SDL_Keycode /*key*/, SDL_Keymod /*mod*/) {}

        /// Movement for the mouse axes, in window units, whoever added it
        virtual void OnMouseMovement(float /*dx*/, float /*dy*/) {}
    };

}  // namespace BECore
