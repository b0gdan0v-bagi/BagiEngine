#pragma once

#include <BECore/Renderer/Render3D/PostSettings.h>
#include <algorithm>
#include <cstdint>

namespace BECore {

    /**
     * @brief The lens of DepthOfFieldSettings for one picture: what the circle of confusion of a point is made of
     *
     * CircleOfConfusion() here and in `config/shaders/DepthOfField.slangh` are one definition in two languages. A lens of zeros blurs nothing.
     */
    struct DepthOfFieldLens {
        float farBlur = 0.0f;        ///< pixels: the radius at an endless distance, before the cap
        float focusDistance = 1.0f;  ///< the view depth that is sharp, above 0
        float maxBlur = 0.0f;        ///< pixels: the largest radius on either side of the focus
    };

    namespace Details {

        // Far beyond any scene: they keep an endless setting from making a lens that is not a number
        constexpr float kMaxDepthOfFieldAperture = 1.0e6f;
        constexpr float kMaxDepthOfFieldFocus = 1.0e9f;
        constexpr float kMaxDepthOfFieldFarBlur = 1.0e9f;

    }  // namespace Details

    /// Whether @p settings ask for a blur: all of the three above 0 (a value that is not a number is not)
    [[nodiscard]] constexpr bool IsDepthOfFieldOn(const DepthOfFieldSettings& settings) {
        return settings.aperture > 0.0f && settings.focusDistance > 0.0f && settings.maxBlur > 0.0f;
    }

    /**
     * @brief The lens of @p settings for a picture of @p height pixels that a perspective camera with @p tanHalfFovY drew
     *
     * A lens of the diameter `aperture` focused at `focusDistance` shows a point at an endless distance as a disk of the radius
     * `aperture * height / (4 * focusDistance * tanHalfFovY)` pixels. Settings that are off, or a picture without a size, give zeros.
     */
    [[nodiscard]] constexpr DepthOfFieldLens MakeDepthOfFieldLens(const DepthOfFieldSettings& settings, uint32_t height, float tanHalfFovY) {
        DepthOfFieldLens lens;
        if (!IsDepthOfFieldOn(settings) || height == 0 || !(tanHalfFovY > 0.0f)) {
            return lens;
        }
        const float pixels = static_cast<float>(height);
        const float aperture = std::min(settings.aperture, Details::kMaxDepthOfFieldAperture);
        lens.focusDistance = std::min(settings.focusDistance, Details::kMaxDepthOfFieldFocus);
        lens.farBlur = std::min(aperture * pixels / (4.0f * lens.focusDistance * tanHalfFovY), Details::kMaxDepthOfFieldFarBlur);
        lens.maxBlur = std::min(settings.maxBlur, kMaxDepthOfFieldBlur) * pixels;
        return lens;
    }

    /// The signed radius, in pixels, of the circle of confusion of a point at @p viewDepth (above 0): negative before the focus, 0 at it
    /// Reference of the shader for the tests, the engine does not call it
    [[nodiscard]] constexpr float CircleOfConfusion(float viewDepth, const DepthOfFieldLens& lens) {
        return std::clamp(lens.farBlur * (1.0f - lens.focusDistance / viewDepth), -lens.maxBlur, lens.maxBlur);
    }

}  // namespace BECore
