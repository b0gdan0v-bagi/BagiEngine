#pragma once

#include <BECore/Math/Color.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <numbers>

namespace BECore {

    /**
     * @brief The shadow of a directional light. The caller names the part of the world the shadow map covers: a box along the light that holds the
     * sphere of `radius` around `center`. What lies outside that box casts no shadow and is lit.
     */
    struct DirectionalShadow {
        static constexpr float kDefaultRadius = 10.0f;
        static constexpr uint32_t kDefaultResolution = 1024;
        static constexpr float kDefaultBias = 0.05f;

        Vec3 center;                               ///< world space
        float radius = kDefaultRadius;             ///< world units, above 0; the larger, the coarser the shadow's edge
        uint32_t resolution = kDefaultResolution;  ///< texels along a side of the shadow map, above 0
        /// World units along the light that a surface may lie behind what the map holds and still be lit; grows as the surface slants away from
        /// the light. Too small stripes lit surfaces, too large lifts a shadow off the foot of its caster, so it follows `radius / resolution`: the
        /// filter reaches two texels from a point, and a bias under their width stripes.
        float bias = kDefaultBias;
    };

    /// A light that is far away: every point is lit from the same side
    struct DirectionalLight {
        Vec3 direction{-0.3f, -1.0f, -0.5f};  ///< the way the light travels (from the lamp into the scene), world space; need not be unit
        Color color{255, 255, 255, 255};      ///< sRGB bytes; the alpha is not used
        float intensity = 1.0f;
        Optional<DirectionalShadow> shadow;  ///< none: the light casts no shadow
    };

    /// The cone of a spot light. The angles are those of the whole cone, as Camera3D::fovYRadians is
    struct SpotCone {
        static constexpr float kDefaultInnerAngleRadians = std::numbers::pi_v<float> / 6.0f;
        static constexpr float kDefaultOuterAngleRadians = std::numbers::pi_v<float> / 4.0f;

        Vec3 direction{0.0f, -1.0f, 0.0f};                    ///< the way the light travels along the axis, world space; need not be unit
        float innerAngleRadians = kDefaultInnerAngleRadians;  ///< full light within it
        float outerAngleRadians = kDefaultOuterAngleRadians;  ///< no light past it
    };

    /// A light at a place, which reaches `range` around it: a point light, or with a `cone` a spot
    struct LocalLight {
        static constexpr float kDefaultRange = 10.0f;

        Vec3 position;                    ///< world space
        Color color{255, 255, 255, 255};  ///< sRGB bytes; the alpha is not used
        /// What a surface facing the lamp one world unit away gets, as DirectionalLight::intensity; it falls off with the square of the distance
        float intensity = 1.0f;
        float range = kDefaultRange;  ///< world units; past it there is no light
        Optional<SpotCone> cone;      ///< none: the light goes to every side
    };

    /// The light every surface gets, from any side
    struct Ambient {
        Color color{255, 255, 255, 255};
        float intensity = 0.2f;
    };

}  // namespace BECore
