#pragma once

#include <BECore/Types/Types.h>
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace BECore {

    /// A level border at the distance D blends over D * (1 -+ this)
    inline constexpr float kLodFadeMargin = 0.1f;
    /// The share of the draw distance, at its end, over which a copy fades to nothing
    inline constexpr float kLodFadeEndShare = 0.1f;

    /// In which sizes on screen and up to which distance the copies of an InstanceSet are drawn (InstanceSet::fade)
    struct LodFade {
        float radius = 0.0f;          ///< world metres of a copy of size 1, the sphere a screen size is of
        float nearScreenSize = 0.0f;  ///< copies are drawn below it, a Camera3D::ScreenSize(); 0: no bound
        float farScreenSize = 0.0f;   ///< and at or above it; 0: none
        float drawDistance = 0.0f;    ///< metres, the same for every size of copy; 0: none
    };

    /// A LodFade as distances from one camera, in metres; 0: none. The shaders' form is `config/shaders/LodFade.slangh`
    struct LodFadeBorders {
        float nearBorder = 0.0f;  ///< from which a copy of size 1 is drawn; a copy of size k has k times that
        float farBorder = 0.0f;   ///< up to which a copy of size 1 is drawn, times k alike
        float endStart = 0.0f;    ///< where the fade to the draw distance starts, for every size
        float end = 0.0f;         ///< the draw distance
    };

    /// Which pixels a copy keeps: those whose LodFadeNoise() is at or above `out` and below `in`. Two sets that name one border share the
    /// pixels of a copy exactly, at every distance and with no state
    struct LodFadeShares {
        float in = 1.0f;   ///< switched in past the near border
        float out = 0.0f;  ///< gone past the far border or the draw distance

        [[nodiscard]] bool Keeps(float noise) const {
            return out <= noise && noise < in;
        }
    };

    /// Where the codes of EncodeInstanceFade() start, one per direction. Both lie in [4, 8), where the floats are equally far apart, so that
    /// the two of a pair @p t, -t decode to one threshold and leave no pixel to neither
    inline constexpr float kInstanceFadeIn = 4.0f;
    inline constexpr float kInstanceFadeOut = 6.0f;

    /// InstanceData::pbr.w of one instance that fades by @p fade (MeshInstance::fade, in [-1, 1] and not 0): negative, so no shader takes it for
    /// a bend of the wind
    [[nodiscard]] inline float EncodeInstanceFade(float fade) {
        return fade > 0.0f ? -(kInstanceFadeIn + fade) : -(kInstanceFadeOut - fade);
    }

    /// The shares of an instance from what EncodeInstanceFade() wrote
    /// Reference of the shader for the tests, the engine does not call it
    [[nodiscard]] inline LodFadeShares DecodeInstanceFade(float code) {
        const float value = -code;
        if (value >= kInstanceFadeOut) {
            return {.out = value - kInstanceFadeOut};
        }
        return {.in = value - kInstanceFadeIn};
    }

    /// @p fade as a camera of the vertical field of view with the tangent @p tanHalfFovY of its half sees it
    [[nodiscard]] inline LodFadeBorders MakeLodFadeBorders(const LodFade& fade, float tanHalfFovY) {
        // Camera3D::ScreenSize() solved for the distance; what gives no distance above 0 is no border
        const auto distanceOf = [&fade, tanHalfFovY](float screenSize) {
            const float distance = screenSize > 0.0f ? fade.radius / (screenSize * tanHalfFovY) : 0.0f;
            return distance > 0.0f && std::isfinite(distance) ? distance : 0.0f;
        };
        LodFadeBorders borders{distanceOf(fade.nearScreenSize), distanceOf(fade.farScreenSize)};
        if (fade.drawDistance > 0.0f && std::isfinite(fade.drawDistance)) {
            borders.endStart = fade.drawDistance * (1.0f - kLodFadeEndShare);
            borders.end = fade.drawDistance;
        }
        return borders;
    }

    /// 0 up to the distance @p start, 1 from @p end, linear between
    /// Reference of the shader for the tests, the engine does not call it
    [[nodiscard]] inline float LodFadeRamp(float distance, float start, float end) {
        constexpr float kLeastWidth = 1e-6f;
        return std::clamp((distance - start) / std::max(end - start, kLeastWidth), 0.0f, 1.0f);
    }

    /// Of a copy of size @p size whose root is @p distance from the camera
    /// Reference of the shader for the tests, the engine does not call it
    [[nodiscard]] inline LodFadeShares ComputeLodFadeShares(const LodFadeBorders& borders, float distance, float size) {
        const auto pastBorder = [distance, size](float border) {
            const float at = border * size;
            return LodFadeRamp(distance, at * (1.0f - kLodFadeMargin), at * (1.0f + kLodFadeMargin));
        };
        LodFadeShares shares;
        if (borders.nearBorder > 0.0f) {
            shares.in = pastBorder(borders.nearBorder);
        }
        if (borders.farBorder > 0.0f) {
            shares.out = pastBorder(borders.farBorder);
        }
        if (borders.end > 0.0f) {
            shares.out = std::max(shares.out, LodFadeRamp(distance, borders.endStart, borders.end));
        }
        return shares;
    }

    /// Whether some copy of a size between @p minSize and @p maxSize, at a distance between @p nearest and @p farthest, may keep a pixel. It may
    /// say so of copies that keep none as the draw distance fades them, never no of one that keeps some
    [[nodiscard]] inline bool CanLodFadeDraw(const LodFadeBorders& borders, float nearest, float farthest, float minSize, float maxSize) {
        if (borders.end > 0.0f) {
            if (!(nearest < borders.end)) {
                return false;
            }
            farthest = std::min(farthest, borders.end);
        }
        if (borders.farBorder > 0.0f) {
            // A far border not beyond the near one leaves every copy at least as far out as it is in
            if (!(borders.nearBorder < borders.farBorder) || !(nearest < borders.farBorder * (1.0f + kLodFadeMargin) * maxSize)) {
                return false;
            }
        }
        return !(borders.nearBorder > 0.0f) || farthest > borders.nearBorder * (1.0f - kLodFadeMargin) * minSize;
    }

    /// The value in (0, 1) the pixel (@p x, @p y) of a target compares a copy's shares with: a 4 x 4 Bayer pattern
    /// Reference of the shader for the tests, the engine does not call it
    [[nodiscard]] inline float LodFadeNoise(uint32_t x, uint32_t y) {
        constexpr uint32_t kSide = 4;
        // The 2 x 2 pattern {0, 2; 3, 1}, taken of the low bit of each coordinate and then of the high one
        const auto two = [](uint32_t column, uint32_t row) { return 2 * (column ^ row) + row; };
        const uint32_t rank = kSide * two(x & 1u, y & 1u) + two((x >> 1u) & 1u, (y >> 1u) & 1u);
        return (static_cast<float>(rank) + 0.5f) / static_cast<float>(kSide * kSide);
    }

}  // namespace BECore
