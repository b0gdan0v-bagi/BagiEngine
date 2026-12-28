#pragma once

#include <BECore/Math/Rect.h>
#include <cmath>

namespace BECore {

    /**
     * @brief Maps scene units to pixels of the render output: pixel = unit * scale + offset.
     *
     * The default is the identity (one unit is one pixel). Fit() builds the transform that shows a view of a fixed size
     * in an output of any size, Camera() the one of a 2D camera over such a view, and Compose() chains them.
     */
    struct ViewTransform {
        float scale = 1.0f;
        float offsetX = 0.0f;
        float offsetY = 0.0f;
        float zoom = 1.0f;  ///< the camera's share of `scale`, so that a reader can tell it from the share of the fit
        /// The `scale` a passing effect (a show / hide transition) stretches from: text is made for this one, not for every value on the way. 0: `scale` is its own resting scale
        float restingScale = 0.0f;

        /// The sizes a text is rasterized at under a zooming camera, per doubling of the zoom: more steps stretch a glyph less and make more atlases
        static constexpr float kRasterStepsPerDoubling = 4.0f;

        /**
         * @brief Scale a view of viewWidth x viewHeight units uniformly to the largest size that fits the output, and
         *        center it. The free sides of the output stay empty (bars). The identity when a size is not positive.
         */
        [[nodiscard]] static constexpr ViewTransform Fit(float viewWidth, float viewHeight, float outputWidth, float outputHeight) {
            if (viewWidth <= 0.0f || viewHeight <= 0.0f || outputWidth <= 0.0f || outputHeight <= 0.0f) {
                return {};
            }
            const float scaleX = outputWidth / viewWidth;
            const float scaleY = outputHeight / viewHeight;
            const float scale = scaleX < scaleY ? scaleX : scaleY;
            return {scale, (outputWidth - viewWidth * scale) * 0.5f, (outputHeight - viewHeight * scale) * 0.5f};
        }

        /**
         * @brief The map from scene units to view units of a camera that shows the scene point (positionX, positionY) at
         *        the center of a view of viewWidth x viewHeight units, magnified @p zoom times about it. @p zoom is above 0.
         */
        [[nodiscard]] static constexpr ViewTransform Camera(float positionX, float positionY, float zoom, float viewWidth, float viewHeight) {
            return {zoom, viewWidth * 0.5f - positionX * zoom, viewHeight * 0.5f - positionY * zoom, zoom};
        }

        /// The map that applies @p inner first and this one to its result
        [[nodiscard]] constexpr ViewTransform Compose(const ViewTransform& inner) const {
            const float resting = restingScale != 0.0f || inner.restingScale != 0.0f ? RestScale() * inner.RestScale() : 0.0f;
            return {scale * inner.scale, offsetX + inner.offsetX * scale, offsetY + inner.offsetY * scale, zoom * inner.zoom, resting};
        }

        [[nodiscard]] constexpr float RestScale() const {
            return restingScale != 0.0f ? restingScale : scale;
        }

        /**
         * @brief The pixels per unit a text is laid out and rasterized at: RestScale() itself without a zoom, else the share of the fit times
         *        the zoom rounded up to the next step, so that a smoothly zooming camera asks for few sizes and a glyph is only ever shrunk.
         */
        [[nodiscard]] float RasterScale() const {
            if (zoom == 1.0f || zoom <= 0.0f) {
                return RestScale();
            }
            // A zoom that is a step but for rounding stays on it
            constexpr float kStepSlack = 1e-3f;
            const float step = std::ceil(std::log2(zoom) * kRasterStepsPerDoubling - kStepSlack);
            // The division gives back the fit only up to its last bits, which would lay a text out again for every zoom value
            constexpr float kFitPrecision = 65536.0f;
            int exponent = 0;
            const float mantissa = std::frexp(RestScale() / zoom, &exponent);
            const float fit = std::ldexp(std::round(mantissa * kFitPrecision) / kFitPrecision, exponent);
            return fit * std::exp2(step / kRasterStepsPerDoubling);
        }

        [[nodiscard]] constexpr Rect ToOutput(float x, float y, float w, float h) const {
            return {x * scale + offsetX, y * scale + offsetY, w * scale, h * scale};
        }

        [[nodiscard]] constexpr float ToViewX(float outputX) const {
            return (outputX - offsetX) / scale;
        }

        [[nodiscard]] constexpr float ToViewY(float outputY) const {
            return (outputY - offsetY) / scale;
        }

        [[nodiscard]] friend constexpr bool operator==(const ViewTransform&, const ViewTransform&) = default;
    };

}  // namespace BECore
