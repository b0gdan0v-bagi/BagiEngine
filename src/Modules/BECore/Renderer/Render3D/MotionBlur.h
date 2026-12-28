#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/Renderer/Render3D/MotionVectors.h>
#include <BECore/Renderer/Render3D/PostSettings.h>
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace BECore {

    /// The time MotionBlurSettings::strength is a share of, and what two moments count as apart when their times say nothing
    inline constexpr float kMotionBlurReferenceInterval = 1.0f / 60.0f;

    /**
     * @brief How MotionBlurSettings turn the motion vectors of one picture into streaks
     *
     * A streak reaches the same way to both sides of its pixel, so it is kept as its half. HalfStreak() here and in
     * `config/shaders/MotionBlur.slangh` are one definition in two languages. A shutter of zeros blurs nothing.
     */
    struct MotionBlurShutter {
        Vec2 motionToPixels;         ///< per axis: the pixels of the half streak per unit of motion (a share of the picture)
        float maxHalfLength = 0.0f;  ///< pixels: the longest half streak
        uint32_t tileSize = 1;       ///< the side of a tile: maxHalfLength in whole pixels, at least 1, so no streak reaches past the next tile
    };

    namespace Details {

        // Far beyond any picture: they keep an endless setting or a tiny interval from making a shutter that is not a number
        constexpr float kMaxMotionBlurStrength = 1.0e3f;
        constexpr float kMaxMotionBlurShare = 1.0e6f;

    }  // namespace Details

    /// Whether @p settings ask for a blur: both above 0 (a value that is not a number is not)
    [[nodiscard]] constexpr bool IsMotionBlurOn(const MotionBlurSettings& settings) {
        return settings.strength > 0.0f && settings.maxLength > 0.0f;
    }

    /**
     * @brief The shutter of @p settings for a picture of @p width x @p height, drawn @p interval seconds after the previous moment
     *
     * The shutter is open for `strength * kMotionBlurReferenceInterval` seconds, so what moves at one speed on screen leaves one streak at any
     * frame rate. An interval not above 0 (or not a number) says nothing: the moments then count as kMotionBlurReferenceInterval apart, and the
     * streak follows the frame rate. Settings that are off, or a picture without a size, give zeros.
     */
    [[nodiscard]] constexpr MotionBlurShutter MakeMotionBlurShutter(const MotionBlurSettings& settings, uint32_t width, uint32_t height, float interval) {
        MotionBlurShutter shutter;
        if (!IsMotionBlurOn(settings) || width == 0 || height == 0) {
            return shutter;
        }
        const float apart = interval > 0.0f ? interval : kMotionBlurReferenceInterval;
        const float open = std::min(settings.strength, Details::kMaxMotionBlurStrength) * kMotionBlurReferenceInterval;
        const float halfShare = 0.5f * std::min(open / apart, Details::kMaxMotionBlurShare);
        shutter.motionToPixels = Vec2{static_cast<float>(width) * halfShare, static_cast<float>(height) * halfShare};
        shutter.maxHalfLength = 0.5f * std::min(settings.maxLength, kMaxMotionBlurLength) * static_cast<float>(height);
        const uint32_t whole = static_cast<uint32_t>(shutter.maxHalfLength);
        shutter.tileSize = std::max(static_cast<float>(whole) < shutter.maxHalfLength ? whole + 1 : whole, 1u);
        return shutter;
    }

    /// The half streak, in pixels, of a pixel of the motion vector @p motion: cut to the longest one, and none for what had no place on the
    /// previous picture (kOffPictureMotion on both axes), whose direction means nothing
    /// Reference of the shader for the tests, the engine does not call it
    [[nodiscard]] inline Vec2 HalfStreak(const Vec2& motion, const MotionBlurShutter& shutter) {
        if (motion.x == kOffPictureMotion && motion.y == kOffPictureMotion) {
            return Vec2{};
        }
        Vec2 streak{motion.x * shutter.motionToPixels.x, motion.y * shutter.motionToPixels.y};
        const float squared = streak.x * streak.x + streak.y * streak.y;
        if (squared > shutter.maxHalfLength * shutter.maxHalfLength) {
            const float scale = shutter.maxHalfLength / std::sqrt(squared);
            streak = Vec2{streak.x * scale, streak.y * scale};
        }
        return streak;
    }

    /// How many tiles of @p tileSize, above 0, cover @p side pixels
    [[nodiscard]] constexpr uint32_t MotionBlurTileCount(uint32_t side, uint32_t tileSize) {
        return side / tileSize + (side % tileSize != 0 ? 1u : 0u);
    }

}  // namespace BECore
