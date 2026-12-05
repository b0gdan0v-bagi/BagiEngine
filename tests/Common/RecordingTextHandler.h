#pragma once

#include <BECore/Input/UITextInput.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <utility>

namespace BECore::Tests {

    /// A text field that records what the text focus tells it. A hook runs once from inside its callback and may destroy the handler
    class RecordingTextHandler : public IUITextHandler {
    public:
        [[nodiscard]] bool KeepsTextFocus() const override {
            return keeps;
        }

        [[nodiscard]] TextInputRequest GetTextInputRequest() const override {
            return request;
        }

        void OnTextInput(StringView utf8) override {
            texts.emplace_back(utf8.data(), utf8.size());
            RunOnce(onText);
        }

        void OnTextEditing(StringView composition) override {
            compositions.emplace_back(composition.data(), composition.size());
        }

        void OnTextKey(SDL_Keycode key, SDL_Keymod /*mod*/, bool /*repeat*/) override {
            keys.push_back(key);
            RunOnce(onKey);
        }

        void OnTextFocusLost() override {
            ++losses;
            RunOnce(onLost);
        }

        bool keeps = true;
        TextInputRequest request{Rect(10.0f, 20.0f, 100.0f, 30.0f), false};
        Vector<String> texts;
        Vector<String> compositions;
        Vector<SDL_Keycode> keys;
        int losses = 0;
        MoveOnlyFunction<void()> onText;
        MoveOnlyFunction<void()> onKey;
        MoveOnlyFunction<void()> onLost;

    private:
        static void RunOnce(MoveOnlyFunction<void()>& hook) {
            // Moved out first: the hook may destroy the handler that holds it
            if (MoveOnlyFunction<void()> running = std::move(hook)) {
                running();
            }
        }
    };

}  // namespace BECore::Tests
