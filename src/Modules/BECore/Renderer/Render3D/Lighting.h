#pragma once

#include <BECore/Math/Color.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Math/Vec3d.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <numbers>

namespace BECore {

    /// The most cascades a DirectionalShadow has; `Shadows.slangh` and the Frame block of the lit shaders hold as many
    constexpr uint32_t kMaxShadowCascades = 4;

    /**
     * @brief The shadow of a directional light, in one of two ways of saying what the shadow map covers
     *
     * With `cascades` 0 the caller names it: a box along the light that holds the sphere of `radius` around `center`. What lies outside that box
     * casts no shadow and is lit. Otherwise it follows the camera: the view up to `distance` is cut into `cascades` parts by depth, each with a map
     * of its own that is finer the nearer the part is (`ShadowCascades.h`), and `center` and `radius` are not read.
     */
    struct DirectionalShadow {
        static constexpr float kDefaultRadius = 10.0f;
        static constexpr uint32_t kDefaultResolution = 1024;
        static constexpr float kDefaultBias = 0.05f;
        static constexpr float kDefaultDistance = 50.0f;

        Vec3 center;                               ///< world space
        float radius = kDefaultRadius;             ///< world units, above 0; the larger, the coarser the shadow's edge
        uint32_t resolution = kDefaultResolution;  ///< texels along a side of the shadow map, above 0; with cascades of the map of each
        /// World units along the light that a surface may lie behind what the map holds and still be lit; grows as the surface slants away from
        /// the light. Too small stripes lit surfaces, too large lifts a shadow off the foot of its caster, so it follows `radius / resolution`: the
        /// filter reaches two texels from a point, and a bias under their width stripes. With cascades it is that of the nearest one, never under two
        /// of its texels, and each further one's grows as its texel does.
        float bias = kDefaultBias;
        uint32_t cascades = 0;  ///< 0: the box of `center` and `radius`; more than kMaxShadowCascades counts as that
        /// With cascades, how far from the camera shadows reach, world units of view depth; cut to the camera's far plane, above its near one
        float distance = kDefaultDistance;
        /// With cascades, the place of the zero the world positions are counted from (Scene::GetOrigin()): their texels are fixed against places,
        /// so a shadow edge does not move when that zero does
        Vec3d origin;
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
