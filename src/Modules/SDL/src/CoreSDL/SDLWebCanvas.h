#pragma once

#include <BECore/Types/Types.h>

struct SDL_Window;

namespace BECore {

    /// A window size in window units (the units of SDL_SetWindowSize)
    struct WebCanvasSize {
        int width = 0;
        int height = 0;
    };

    /**
     * @brief The window size that makes the canvas fill a browser window of the given inner size.
     *
     * Rounds to whole units and never goes below the minimum (a minimised or not yet laid out page reports 0, and
     * the renderer cannot make a surface of that size). A size that is not a finite number counts as 0. Pure: no I/O,
     * so it runs, and is tested, on every platform.
     */
    WebCanvasSize FitWindowSize(double innerWidth, double innerHeight, int minWidth, int minHeight);

    /// The part of a window that is free of notches and system bars, in window units
    struct WebSafeArea {
        double x = 0.0;
        double y = 0.0;
        double width = 0.0;
        double height = 0.0;
    };

    /**
     * @brief The safe area of a window of the given size from the four insets (CSS env(safe-area-inset-*)).
     *
     * An inset that is not a finite number or is negative counts as 0, an inset larger than the window is cut to the
     * window. The result is never empty: when the insets leave no width or no height, it is the whole window. Pure,
     * so it runs, and is tested, on every platform.
     */
    WebSafeArea SafeAreaFromInsets(double width, double height, double top, double right, double bottom, double left);

#ifdef __EMSCRIPTEN__
    /**
     * @brief Makes a window follow the browser window and keeps the safe-area insets of the page. Emscripten builds only.
     *
     * Install() sets the window to the inner size of the page now and on every resize of the page and every change of its
     * fullscreen state (SDL then resizes the canvas, and the backing store is devicePixelRatio times larger with
     * SDL_WINDOW_HIGH_PIXEL_DENSITY). The same events (and orientationchange) re-read the safe-area insets of the page and
     * push SDL_EVENT_WINDOW_SAFE_AREA_CHANGED when they changed.
     *
     * The page handlers hold the address of this object, so it stays where it is (no copy) and the window must be destroyed
     * before it: destroying the window removes the handlers (SDL clears every handler of the resize, fullscreenchange and
     * orientationchange events of the page). One per page.
     */
    class WebCanvas {
    public:
        WebCanvas() = default;
        WebCanvas(const WebCanvas&) = delete;
        WebCanvas& operator=(const WebCanvas&) = delete;

        /// Call once, after the window is created
        void Install(SDL_Window* window);

        /// The safe area of the page for a window of the given size, from the insets read at the last change (not per call)
        [[nodiscard]] WebSafeArea GetSafeArea(double width, double height) const;

        /// The handlers of the page call these two; nothing else does
        void OnPageResized(double innerWidth, double innerHeight);
        void OnPageChanged();

    private:
        static constexpr size_t kInsetSides = 4;

        void FitWindow(double innerWidth, double innerHeight) const;
        void RefreshInsets(bool announce);
        void FitAndRefresh(bool announce);

        SDL_Window* _window = nullptr;
        /// The insets of the page as of the last change, in the order of the CSS shorthand (top, right, bottom, left)
        Array<double, kInsetSides> _insets{};
    };
#endif

}  // namespace BECore
