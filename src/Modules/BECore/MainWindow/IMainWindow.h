#pragma once

#include <BECore/MainWindow/TextInputRequest.h>
#include <BECore/MainWindow/WindowSimulation.h>
#include <BECore/Math/Rect.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {
    class IRendererHolder;

    class IMainWindow : public RefCounted {
    public:
        ~IMainWindow() override = default;

        virtual bool Initialize(StringView configPath) = 0;
        virtual void Destroy() = 0;

        virtual bool IsValid() const = 0;

        virtual int GetWidth() const = 0;
        virtual int GetHeight() const = 0;

        /// The id the window events of this window carry (SDL's window id), 0 when it has none
        [[nodiscard]] virtual uint32_t GetWindowId() const {
            return 0;
        }

        /**
         * @brief Output pixels per window unit (1 on a standard display, 2 on a Retina one).
         *
         * GetWidth() / GetHeight() and GetSafeArea() are in window units; multiply by this to get the pixels of the render output.
         */
        virtual float GetPixelDensity() const {
            return 1.0f;
        }

        /// The scale the user set for the display the window is on (1 = 100%); text and touch targets grow with it
        virtual float GetDisplayScale() const {
            return 1.0f;
        }

        /// Sets the title of the window (ComposeWindowTitle makes it); nothing by default, for a window that has none
        virtual void SetTitle(StringView /*title*/) {}

        /// The `title` the window config sets, empty when it sets none: the input of ComposeWindowTitle
        virtual StringView GetConfiguredTitle() const {
            return {};
        }

        /// The part of the window that notches, rounded corners and system bars leave free, in window units; the whole window by default
        virtual Rect GetSafeArea() const {
            return Rect(0.0f, 0.0f, static_cast<float>(GetWidth()), static_cast<float>(GetHeight()));
        }

        /// A machine that is played by touch by itself: a phone, a tablet, a browser whose primary pointer is a finger
        virtual bool IsTouchDevice() const {
            return false;
        }

        /// A window without a person and a display (the SDL dummy driver) that the control API may resize; a real window belongs to the OS
        virtual bool IsHeadless() const {
            return false;
        }

        /// A window no person sees: a headless one, or a real one that is kept hidden. A run behind it is not the person's, so what the program
        /// keeps for the person (the editor's own files, `imgui.ini`) is left alone
        virtual bool IsUnattended() const {
            return IsHeadless();
        }

        /**
         * @brief A real window that the run started hidden (`--hidden-window`), so nobody sees it.
         *
         * False for a headless window (IsHeadless() answers that one) and for a window the person hides or minimises later.
         */
        virtual bool IsHidden() const {
            return false;
        }

        /**
         * @brief Turns the platform's text input on: typed text and the composition of an input method arrive as SDL's text events, and a
         * device without a keyboard shows one.
         *
         * The area of @p request is in window units. Called again while it is on, it takes the new request. Only UITextInput calls it.
         * Nothing by default, for a window that takes no text.
         */
        virtual void StartTextInput(const TextInputRequest& /*request*/) {}

        virtual void StopTextInput() {}

        /// Whether text input is on now. The platform can end it by itself (a person closes the keyboard of a phone)
        [[nodiscard]] virtual bool IsTextInputActive() const {
            return false;
        }

        /**
         * @brief How much of the bottom of the window an on-screen keyboard covers, in window units; 0 when none does or the platform keeps the field in view itself.
         *
         * The platform may change it between frames (a keyboard slides in); the editor ends its work area above it. 0 by default.
         */
        [[nodiscard]] virtual float GetKeyboardInset() const {
            return 0.0f;
        }

        /**
         * @brief Makes a headless window pretend to be @p simulation: the size, the pixel density and the safe area the getters answer.
         *
         * @p simulation passed ValidateWindowSimulation. The default refuses: only a headless window can be simulated.
         */
        virtual std::expected<void, String> Simulate(const WindowSimulation& /*simulation*/) {
            return std::unexpected(String("this window cannot be simulated"));
        }
    };
}  // namespace BECore
