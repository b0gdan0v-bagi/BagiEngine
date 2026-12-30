#pragma once

#include <BECore/Types/Types.h>
#include <Common/FakeMainWindow.h>

namespace BECore::Tests {

    /// A window of a Retina display that keeps what it was asked of its text input
    class RecordingTextWindow : public FakeMainWindow {
    public:
        static constexpr float kDensity = 2.0f;

        RecordingTextWindow() {
            density = kDensity;
        }

        void StartTextInput(const TextInputRequest& request) override {
            starts.push_back(request);
            active = true;
        }

        void StopTextInput() override {
            ++stops;
            active = false;
        }

        [[nodiscard]] bool IsTextInputActive() const override {
            return active;
        }

        [[nodiscard]] float GetKeyboardInset() const override {
            return keyboardInset;
        }

        Vector<TextInputRequest> starts;
        float keyboardInset = 0.0f;
        int stops = 0;
        bool active = false;
    };

}  // namespace BECore::Tests
