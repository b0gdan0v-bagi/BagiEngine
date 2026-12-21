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
            return width;
        }

        int GetHeight() const override {
            return height;
        }

        Rect GetSafeArea() const override {
            return safeArea ? *safeArea : IMainWindow::GetSafeArea();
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
        Optional<Rect> safeArea;  ///< none: the whole window
        float keyboardInset = 0.0f;
        int width = 800;
        int height = 600;
        int stops = 0;
        bool active = false;
    };

}  // namespace BECore::Tests
