#pragma once

#include <algorithm>
#include <cmath>

namespace BECore {

    /// The largest magnitude of a coordinate, a height or a width that a shape or a paint rule of a terrain takes, in metres
    constexpr float kMaxTerrainExtent = 1.0e6f;

    /// Within kMaxTerrainExtent of 0; false for a NaN, as IsTerrainWidth()
    [[nodiscard]] inline bool IsTerrainCoordinate(float value) {
        return std::abs(value) <= kMaxTerrainExtent;
    }

    [[nodiscard]] inline bool IsTerrainWidth(float value) {
        return value >= 0.0f && value <= kMaxTerrainExtent;
    }

    /// 0 to 1 as @p value goes from 0 to 1, with no slope at either end; held outside
    [[nodiscard]] inline float TerrainSmoothStep(float value) {
        const float held = std::clamp(value, 0.0f, 1.0f);
        return held * held * (3.0f - 2.0f * held);
    }

    /// How much of a round or line-shaped mark is at @p distance from it: all of it up to @p radius, none from @p radius + @p blend
    [[nodiscard]] inline float TerrainFade(float distance, float radius, float blend) {
        if (distance <= radius) {
            return 1.0f;
        }
        return distance < radius + blend ? 1.0f - TerrainSmoothStep((distance - radius) / blend) : 0.0f;
    }

}  // namespace BECore
