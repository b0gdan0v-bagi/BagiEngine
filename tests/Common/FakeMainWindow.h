#pragma once

#include <BECore/MainWindow/IMainWindow.h>
#include <BECore/Types/Types.h>

namespace BECore::Tests {

    /// A window with the metrics a test sets; a metric left unset is answered by the default of IMainWindow, so a check can hold that default
    class FakeMainWindow : public IMainWindow {
    public:
        FakeMainWindow() = default;
        FakeMainWindow(int initialWidth, int initialHeight) : width(initialWidth), height(initialHeight) {}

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

        float GetPixelDensity() const override {
            return density ? *density : IMainWindow::GetPixelDensity();
        }

        float GetDisplayScale() const override {
            return displayScale ? *displayScale : IMainWindow::GetDisplayScale();
        }

        Rect GetSafeArea() const override {
            return safeArea ? *safeArea : IMainWindow::GetSafeArea();
        }

        Optional<Rect> safeArea;
        Optional<float> density;
        Optional<float> displayScale;
        int width = 800;
        int height = 600;
    };

}  // namespace BECore::Tests
