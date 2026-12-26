#include "UITextInput.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/InputObserver.h>
#include <BECore/MainWindow/IMainWindow.h>
#include <Events/ClipboardEvents.h>
#include <imgui.h>

namespace BECore {

    namespace {

        /// ImGui's SDL backend shares the window's text input with us; while one of its text boxes types, it is not ours to stop
        bool IsImGuiTyping() {
            return ImGui::GetCurrentContext() != nullptr && ImGui::GetIO().WantTextInput;
        }

    }  // namespace

    void UITextInput::Focus(IUITextHandler& handler) {
        ++_claims;
        if (_handler == &handler) {
            return;
        }
        IUITextHandler* const previous = std::exchange(_handler, &handler);
        if (previous == nullptr) {
            Subscribe<ClipboardEvents::PasteEvent, &UITextInput::OnPaste>(this);
        }
        _sent.reset();
        SendRequest();
        // Last: the callback may move the focus again or destroy either handler
        if (previous != nullptr) {
            previous->OnTextFocusLost();
        }
    }

    void UITextInput::Blur() {
        IUITextHandler* const previous = std::exchange(_handler, nullptr);
        if (previous == nullptr) {
            return;
        }
        Close();
        previous->OnTextFocusLost();
    }

    void UITextInput::Release(const IUITextHandler& handler) {
        if (_handler == &handler) {
            _handler = nullptr;
            Close();
        }
    }

    void UITextInput::Claim(const IUITextHandler& handler) {
        if (_handler == &handler) {
            ++_claims;
        }
    }

    void UITextInput::EndPress(PassKey<UIInput>, uint32_t claimsBefore) {
        if (_claims == claimsBefore) {
            Blur();
        }
    }

    bool UITextInput::DispatchText(StringView utf8) {
        if (_handler == nullptr) {
            return false;
        }
        if (_observer != nullptr) {
            _observer->OnTextTyped(utf8);
        }
        _handler->OnTextInput(utf8);
        return true;
    }

    bool UITextInput::DispatchTextEditing(StringView composition) {
        if (_handler == nullptr) {
            return false;
        }
        _handler->OnTextEditing(composition);
        return true;
    }

    bool UITextInput::DispatchKeyDown(SDL_Keycode key, SDL_Keymod mod, bool repeat) {
        if (_handler == nullptr) {
            return false;
        }
        if (_observer != nullptr) {
            _observer->OnTextKey(key, mod);
        }
        _handler->OnTextKey(key, mod, repeat);
        return true;
    }

    void UITextInput::Update() {
        if (_handler == nullptr) {
            return;
        }
        if (!_handler->KeepsTextFocus()) {
            Blur();
            return;
        }
        const IntrusivePtr<IMainWindow>& window = CoreManager::GetMainWindow();
        if (window && _windowTakesText && !window->IsTextInputActive()) {
            // ImGui's backend stops text input when one of its text boxes is left, whoever started it. Without ImGui the person ended it
            if (ImGui::GetCurrentContext() == nullptr) {
                Blur();
                return;
            }
            _sent.reset();
        }
        SendRequest();
    }

    void UITextInput::SendRequest() {
        const IntrusivePtr<IMainWindow>& window = CoreManager::GetMainWindow();
        if (!window) {
            return;
        }
        TextInputRequest request = _handler->GetTextInputRequest();
        const TextOutputPlacement placement = _placement ? *_placement : TextOutputPlacement{Vec2(), 1.0f / window->GetPixelDensity()};
        const Rect& area = request.area;
        request.area = Rect(placement.origin.x + area.x * placement.scale, placement.origin.y + area.y * placement.scale, area.w * placement.scale, area.h * placement.scale);
        if (_sent && *_sent == request) {
            return;
        }
        _sent = request;
        window->StartTextInput(request);
        _windowTakesText = window->IsTextInputActive();
    }

    void UITextInput::Close() {
        UnsubscribeAll();
        _sent.reset();
        _windowTakesText = false;
        const IntrusivePtr<IMainWindow>& window = CoreManager::GetMainWindow();
        if (window && !IsImGuiTyping()) {
            window->StopTextInput();
        }
    }

    void UITextInput::OnPaste(const ClipboardEvents::PasteEvent& event) {
        DispatchText(StringView(event.text.data(), event.text.size()));
    }

}  // namespace BECore
