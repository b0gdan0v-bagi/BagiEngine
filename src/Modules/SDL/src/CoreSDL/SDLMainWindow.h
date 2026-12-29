#pragma once

#include <BECore/Application/RenderBackendChoice.h>
#include <BECore/MainWindow/IMainWindow.h>
#include <BECore/MainWindow/WindowSimulation.h>
#include <BECore/Math/Rect.h>
#include <BECore/Types/Types.h>
#include <CoreSDL/SDLWebCanvas.h>
#include <Events/SubscriptionHolder.h>
#include <SDL3/SDL.h>

namespace BECore {

    class SDLMainWindow : public IMainWindow, public SubscriptionHolder {
    public:
        SDLMainWindow();
        ~SDLMainWindow() override;

        bool Initialize(StringView configPath) override;
        void Destroy() override;
        bool IsValid() const override;
        int GetWidth() const override;
        int GetHeight() const override;
        [[nodiscard]] uint32_t GetWindowId() const override;
        float GetPixelDensity() const override;
        float GetDisplayScale() const override;
        Rect GetSafeArea() const override;
        bool IsTouchDevice() const override;
        void SetTitle(StringView title) override;
        void StartTextInput(const TextInputRequest& request) override;
        void StopTextInput() override;
        [[nodiscard]] bool IsTextInputActive() const override;
        /// A browser page reads it from the page's visual viewport, Android from the activity of an app with the editor (API 30 and up); any other host
        /// answers 0: SDL's own text input area keeps the field in view there
        [[nodiscard]] float GetKeyboardInset() const override;
        bool IsHeadless() const override {
            return _headless;
        }
        /// Answers from the start option, never from the SDL flags: Initialize() shows a hidden window off every display, so SDL does not call it hidden
        bool IsHidden() const override {
            return _hidden && !_headless;
        }
        bool IsUnattended() const override {
            return _headless || _hidden;
        }
        std::expected<void, String> Simulate(const WindowSimulation& simulation) override;
        StringView GetConfiguredTitle() const override {
            return _configuredTitle;
        }

        /**
         * @brief Makes the window a headless one: call it before Initialize().
         *
         * Initialize() then asks SDL for its dummy video driver (no real window appears, nothing is shown) and takes
         * SDL_WINDOW_VULKAN out of the configured flags, which that driver cannot honour.
         */
        void SetHeadless(bool headless) {
            _headless = headless;
        }

        /**
         * @brief Gives a headless window the size and density it starts with instead of the config's size at density 1.
         *
         * Call it before Initialize(); a value that is not given stays the config's. Initialize() fails when the two together break
         * ValidateWindowSimulation (the output side of a config size times a density is only known there). A window that is not headless ignores it.
         */
        void SetHeadlessSimulation(Optional<WindowSize> size, Optional<float> density) {
            _startSize = size;
            _startDensity = density;
        }

        /**
         * @brief What `--hidden-window` and `--backend` ask of a real window: call it before Initialize().
         *
         * The flags of the config are changed by SDLUtils::ApplyStartOptions. @p backend is the choice CreateSdlApplication derived (the command line,
         * or the SDL GPU API when the config names that renderer: SDLUtils::WindowBackendFor), not the command line alone. The renderer reads
         * it back (GetBackend()), so the choice has one owner. A headless window ignores @p hidden.
         */
        void SetStartOptions(bool hidden, RenderBackendChoice backend) {
            _hidden = hidden;
            _backend = backend;
        }

        [[nodiscard]] RenderBackendChoice GetBackend() const {
            return _backend;
        }

        SDL_Window* GetSDLWindow() const {
            return _window;
        }

    private:
        /// A headless window is asked for its simulation; the SDL window of the dummy driver is in output pixels, not in window units
        [[nodiscard]] bool IsSimulated() const {
            return _headless && _window != nullptr;
        }

        SDL_Window* _window = nullptr;
        // The start size: the answer of GetWidth() / GetHeight() of a real window while there is no window or SDL cannot tell
        int _width = 0;
        int _height = 0;
        String _configuredTitle;
        bool _headless = false;
        bool _hidden = false;
        bool _textInputDigits = false;  ///< the keyboard the running text input was started with
        RenderBackendChoice _backend = RenderBackendChoice::Auto;
        /// What SetHeadlessSimulation() asked for; kept over Destroy(), like _headless
        Optional<WindowSize> _startSize;
        Optional<float> _startDensity;
        /// The state of a headless window while it exists: the answers of GetWidth(), GetHeight(), GetPixelDensity() and GetSafeArea()
        WindowSimulation _simulation;
#ifdef __EMSCRIPTEN__
        /// The page handlers hold its address until the window is destroyed, which the destructor does before this member goes
        WebCanvas _webCanvas;
#endif
    };

}  // namespace BECore
