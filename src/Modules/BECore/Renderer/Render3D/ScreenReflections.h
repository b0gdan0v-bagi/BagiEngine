#pragma once

#include <cmath>
#include <cstdint>

namespace BECore {

    /// The blurred halvings of the lit picture that a reflection reads besides the picture itself (ScreenReflectionSource)
    inline constexpr uint32_t kScreenReflectionBlurLevels = 4;

    /// The screen-space reflections of a picture: what smooth opaque surfaces show of the lit picture in the place of the environment
    struct ScreenReflectionSettings {
        float strength = 0.0f;      ///< scales the confidence of a hit; 0 or less is off, above 1 is 1
        float maxRoughness = 0.4f;  ///< a surface rougher than this shows the environment alone
        float maxDistance = 50.0f;  ///< world units: the longest ray
        float thickness = 0.5f;     ///< world units: how far behind the seen depth a ray may be and still hit
    };

    /// Whether a picture reflects under @p settings. Off, nothing is made or recorded for it
    [[nodiscard]] inline bool IsScreenReflectionOn(const ScreenReflectionSettings& settings) {
        // A NaN fails every comparison; a ray without an end or a surface without a back has no march
        return settings.strength > 0.0f && settings.maxRoughness > 0.0f && settings.maxDistance > 0.0f && std::isfinite(settings.maxDistance) && settings.thickness > 0.0f &&
               std::isfinite(settings.thickness);
    }

}  // namespace BECore
