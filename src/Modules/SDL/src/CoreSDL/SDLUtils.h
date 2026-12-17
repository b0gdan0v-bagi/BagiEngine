#pragma once

#include <BECore/Application/RenderBackendChoice.h>
#include <BECore/Renderer/BlendMode.h>
#include <BECore/Types/Types.h>
#include <SDL3/SDL.h>

namespace BECore {

    /// What one run asks of the window flags (ApplicationOptions: `--headless`, `--hidden-window`, `--backend`)
    struct WindowStartOptions {
        bool headless = false;
        bool hidden = false;
        RenderBackendChoice backend = RenderBackendChoice::Auto;
    };

    class SDLUtils {
    public:
        /// The flags of a `|` separated list, spaces around a name allowed; a name that is not known is a warning in the log and adds nothing.
        static SDL_WindowFlags ParseWindowFlags(StringView flagsString);

        /// 0 only for a name that is not known.
        static SDL_WindowFlags GetWindowFlagValue(StringView flagName);

        /**
         * @brief The flags of the config changed for this run; pure, so a test needs no window.
         *
         * Hidden adds a borderless, unfocusable utility window that starts hidden (SDLMainWindow moves it off every display and shows it,
         * because a window the OS knows to be hidden is still paced at the display's refresh rate) and drops SDL_WINDOW_MAXIMIZED and
         * SDL_WINDOW_HIGH_PIXEL_DENSITY: the output is the config's size in pixels on every display, so the numbers of two machines compare. SdlGpu drops SDL_WINDOW_VULKAN (a Metal renderer must not
         * share a Vulkan view), Vulkan adds it, SdlGpuApi drops it on Apple and adds it elsewhere, Auto leaves the config's. A headless window never has it (the dummy driver has no surface).
         */
        [[nodiscard]] static SDL_WindowFlags ApplyStartOptions(SDL_WindowFlags flags, const WindowStartOptions& options);

        /**
         * @brief The backend the window is started for: what the command line asked, or the SDL GPU API when it did not and the config names that renderer.
         *
         * The window is made before the renderer is created, so without this a config that draws over Metal would still get SDL_WINDOW_VULKAN
         * and fail on a Mac that has no Vulkan driver. An explicit choice is a measurement of that backend and is never replaced.
         */
        [[nodiscard]] static RenderBackendChoice WindowBackendFor(RenderBackendChoice requested, bool configNamesSdlGpuApi);

        /// Every flag name `GetWindowFlagValue` knows, sorted.
        static Vector<String> GetWindowFlagNames();

        /// The SDL blend mode of an IRenderer blend mode: straight alpha, additive, and `src * dst + dst * (1 - a)`
        [[nodiscard]] static SDL_BlendMode ToSDLBlendMode(BlendMode mode);
    };

}  // namespace BECore
