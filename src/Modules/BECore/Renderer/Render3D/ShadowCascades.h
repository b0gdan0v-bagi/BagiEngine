#pragma once

#include <BECore/Math/Aabb.h>
#include <BECore/Math/Mat4.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Math/Vec4.h>
#include <BECore/Renderer/Render3D/Camera3D.h>
#include <BECore/Renderer/Render3D/Lighting.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /// How far from a point the filter of the shadow shaders reads, in texels of the map: `kShadowFilterRadius + 1` of `Shadows.slangh`
    constexpr float kShadowFilterReachTexels = 2.0f;

    /// The cascades of a shadow fitted to one camera, as the depth pass draws them and the lit shader reads them
    struct ShadowCascades {
        uint32_t count = 0;  ///< 0: the shadow has none, and nothing below is meant
        /// The light's matrix common to the cascades: x and y in world units across the light, z the depth in the range they all share
        Mat4 base;
        Array<Mat4, kMaxShadowCascades> viewProjections{};  ///< projection * view of the depth pass of each cascade
        /// Per cascade, x: a scale, y and z: an offset, w: the depth bias in map depth units. A point `q = base * p` is at `q.xy * x + yz` of the
        /// cascade's clip space, at the depth `q.z`
        Array<Vec4, kMaxShadowCascades> sampling{};
    };

    /// The maps of the cascades are tiles of one texture: cascade `i` is at column `i % columns`, row `i / columns`, as `Shadows.slangh` reads it
    [[nodiscard]] constexpr uint32_t ShadowAtlasColumns(uint32_t count) {
        return count > 1 ? 2 : 1;
    }

    [[nodiscard]] constexpr uint32_t ShadowAtlasRows(uint32_t count) {
        return count > 2 ? 2 : 1;
    }

    /// The up of the view of a light that travels along the unit @p direction: the world's, unless the light is near the vertical
    [[nodiscard]] Vec3 ShadowLightUp(const Vec3& direction);

    /**
     * @brief Fits the cascades of @p shadow to what @p camera sees on a target of @p aspect, for a light that travels along @p lightDirection
     *
     * Each cascade holds its part of the view with the filter's reach to spare. Its size depends on the lens, the aspect and the distances alone,
     * and it moves over the places (`shadow.origin` added to a position) by whole texels, so shadow edges do not crawl while the camera moves or turns.
     * The nearest comes first.
     *
     * The depth range reaches toward the light past every box of @p casterBounds that lies over a cascade; an element without a box is a
     * caster whose place is unknown, for which it reaches a fixed way past the view.
     *
     * @p lightDirection need not be unit and must not be zero; `shadow.distance` must be above the camera's near plane. Allocates nothing.
     */
    [[nodiscard]] ShadowCascades FitShadowCascades(const Camera3D& camera, float aspect, const Vec3& lightDirection, const DirectionalShadow& shadow, Span<const Optional<Aabb>> casterBounds);

}  // namespace BECore
