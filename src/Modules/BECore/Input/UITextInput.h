#pragma once

#include <BECore/MainWindow/TextInputRequest.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/PassKey.h>
#include <Events/SubscriptionHolder.h>
#include <SDL3/SDL_keycode.h>

namespace BECore {

    class IInputObserver;
    class UIInput;

    namespace ClipboardEvents {
        struct PasteEvent;
    }  // namespace ClipboardEvents

    /**
     * @brief Something a person types into (a text field): what UITextInput calls while it holds the text focus.
     *
     * A handler that is destroyed while it holds the focus calls UITextInput::Release first. Any On* callback may destroy the handler
     * or move the focus.
     */
    class IUITextHandler {
    public:
        virtual ~IUITextHandler() = default;

        /// Asked once a frame; false gives the focus up (the field is hidden, disabled or gone)
        [[nodiscard]] virtual bool KeepsTextFocus() const = 0;

        /// Where the field is, in render output pixels, and which keyboard suits it. Asked once a frame too, so it must not allocate
        [[nodiscard]] virtual TextInputRequest GetTextInputRequest() const = 0;

        /// Typed or pasted text, UTF-8 as the platform gave it (a paste may hold newlines and other control characters). Valid during the call
        virtual void OnTextInput(StringView utf8) = 0;

        /// The text an input method is composing and has not committed yet; empty ends the composition. Valid during the call
        virtual void OnTextEditing(StringView composition) = 0;

        virtual void OnTextKey(SDL_Keycode key, SDL_Keymod mod, bool repeat) = 0;

        /// The focus is gone: Blur() or another handler took it. Not sent after Release()
        virtual void OnTextFocusLost() = 0;
    };

    /// Where the render output lies on the window when it is not the window itself (the editor's viewport): its pixel p is at origin + p * scale, in window units
    struct TextOutputPlacement {
        Vec2 origin;
        float scale = 1.0f;

        [[nodiscard]] constexpr bool operator==(const TextOutputPlacement&) const = default;
    };

    /**
     * @brief The one holder of the keyboard's text focus, a member of UIInput (`CoreManager::GetUIInput().GetTextInput()`).
     *
     * While a handler holds it, the main window has text input on and typed text, composition, key downs and pastes belong to the
     * handler (the Dispatch* answers tell the platform layer to keep them from game code). Without one it does nothing. Rules:
     * `BECore/Input/CLAUDE.md`, "Text focus".
     */
    class UITextInput : private SubscriptionHolder {
    public:
        /// Tells @p observer of the typed text and the keys of the holder, null for nobody; UIInput::SetObserver() sets it
        void SetObserver(IInputObserver* observer) {
            _observer = observer;
        }

        /// Gives the focus to @p handler; the one that held it gets OnTextFocusLost. The holder asking again changes nothing
        void Focus(IUITextHandler& handler);

        /// Takes the focus from its holder, which gets OnTextFocusLost
        void Blur();

        /// Forgets @p handler with no callback, for its destructor; ignored when it does not hold the focus
        void Release(const IUITextHandler& handler);

        /// The holder says that the left press being dispatched is its own, so the press does not blur it
        void Claim(const IUITextHandler& handler);

        [[nodiscard]] bool HasFocus() const {
            return _handler != nullptr;
        }

        [[nodiscard]] bool IsFocused(const IUITextHandler& handler) const {
            return _handler == &handler;
        }

        /// @return true when a focused handler got it, so game code must not
        bool DispatchText(StringView utf8);
        bool DispatchTextEditing(StringView composition);
        bool DispatchKeyDown(SDL_Keycode key, SDL_Keymod mod, bool repeat);

        /// Whoever shows the render output somewhere inside the window says where, so the window is told where the field really is; empty: the output fills the window.
        /// Taken at the next Update() or Focus()
        void SetOutputPlacement(const Optional<TextOutputPlacement>& placement) {
            _placement = placement;
        }

        /// Once per frame, after the input: blurs a holder that no longer keeps the focus and keeps the window's text input in step with it
        void Update();

        /// UIInput takes this before it walks the handlers with a left press and hands it to EndPress after
        [[nodiscard]] uint32_t BeginPress(PassKey<UIInput>) const {
            return _claims;
        }

        /// Blurs when the press since BeginPress() was neither claimed nor focused anything: a click outside, whoever took it
        void EndPress(PassKey<UIInput>, uint32_t claimsBefore);

    private:
        /// Gives the window the holder's request when it differs from the last one given
        void SendRequest();
        /// Ends what the focus started: the paste subscription and the window's text input
        void Close();
        void OnPaste(const ClipboardEvents::PasteEvent& event);

        IUITextHandler* _handler = nullptr;
        IInputObserver* _observer = nullptr;
        Optional<TextInputRequest> _sent;  ///< in window units; empty when the window was asked for nothing
        Optional<TextOutputPlacement> _placement;
        uint32_t _claims = 0;
        bool _windowTakesText = false;  ///< the window said text input is on after the last request, so an "off" later is an end from outside
    };

}  // namespace BECore
