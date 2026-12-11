#pragma once

#include <cmath>

namespace BECore {

    /**
     * @brief The bottom of the window that an on-screen keyboard of a browser covers, in window units.
     *
     * The page tells the canvas' rectangle and the visible part of the page in CSS pixels: the canvas is as wide as the window, so the scale to window
     * units is the ratio of the widths. Never negative; 0 for a canvas or a window with no width and for non-finite input. Pure, so it is tested on every platform.
     *
     * @param canvasBottomCss the bottom edge of the canvas in the page's viewport
     * @param visibleBottomCss the bottom edge of the part of the page the keyboard leaves (`visualViewport.offsetTop + height`)
     */
    [[nodiscard]] inline float KeyboardInsetUnits(float canvasBottomCss, float visibleBottomCss, float canvasWidthCss, float windowWidthUnits) {
        if (!std::isfinite(canvasBottomCss) || !std::isfinite(visibleBottomCss) || !std::isfinite(canvasWidthCss) || !std::isfinite(windowWidthUnits)) {
            return 0.0f;
        }
        if (canvasWidthCss <= 0.0f || windowWidthUnits <= 0.0f) {
            return 0.0f;
        }
        const float coveredCss = canvasBottomCss - visibleBottomCss;
        return coveredCss > 0.0f ? coveredCss * (windowWidthUnits / canvasWidthCss) : 0.0f;
    }

}  // namespace BECore
