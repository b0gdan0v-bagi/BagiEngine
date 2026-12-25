#pragma once

#include <BECore/Utils/EnumUtils.h>
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace BECore {

    CORE_ENUM(AmbientOcclusionQuality, uint8_t,
              Low,     ///< worked out at half the picture's size, with few taps
              Medium,  ///< at half the size, with twice the taps
              High)    ///< at the picture's size

    /// The screen-space ambient occlusion of a picture (AmbientOcclusionPass): how much of the ambient light the geometry around a point keeps
    /// from it
    struct AmbientOcclusionSettings {
        float strength = 0.0f;  ///< 0 to 1: how dark an occluded point gets; 0 or less is off, above 1 is 1
        float radius = 0.5f;    ///< world units: how far geometry occludes; not above 0 is off
        AmbientOcclusionQuality quality = AmbientOcclusionQuality::Medium;
    };

    /// The strength a picture takes of @p settings, 0 to 1. 0 is off: nothing is made or recorded for it
    [[nodiscard]] inline float AmbientOcclusionStrengthOf(const AmbientOcclusionSettings& settings) {
        // A NaN fails both comparisons
        const bool on = settings.strength > 0.0f && settings.radius > 0.0f && std::isfinite(settings.radius);
        return on ? std::min(settings.strength, 1.0f) : 0.0f;
    }

}  // namespace BECore
