#pragma once

#include <BECore/MainWindow/IMainWindow.h>
#include <BECore/Types/Types.h>

namespace BECore::Tests {

    /// A window of a Retina display that keeps what it was asked of its text input
    class RecordingTextWindow : public IMainWindow {
    public:
        static constexpr float kDensity = 2.0f;

        bool Initialize(StringView /*configPath*/) override {
            return true;
        }

        void Destroy() override {}

        bool IsValid() const override {
            return true;
        }

        int GetWidth() const override {
            return 800;
        }

        int GetHeight() const override {
            return 600;
        }

        float GetPixelDensity() const override {
            return kDensity;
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
