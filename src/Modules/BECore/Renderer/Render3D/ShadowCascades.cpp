#include "ShadowCascades.h"

#include <cmath>

namespace BECore {

    namespace {

        constexpr Vec3 kWorldUp{0.0f, 1.0f, 0.0f};
        constexpr Vec3 kSteepLightUp{0.0f, 0.0f, 1.0f};
        constexpr float kSteepLightY = 0.99f;  // a light nearer to the vertical than this has no use for the world's up
        // The split distances lie between the logarithmic scheme, which gives every cascade the same size on screen, and the uniform one, which
        // does not spend most of the cascades on what is next to the camera
        constexpr float kLogarithmicShare = 0.5f;
        // Besides the filter's reach: snapping moves a cascade by up to half a texel
        constexpr float kSnapPaddingTexels = 1.0f;
        constexpr float kUnknownCasterReach = 100.0f;
        // Of the depth range, kept past the nearest caster to the light, which rounding would otherwise clip where it lies on the near plane
        constexpr float kDepthPadding = 0.01f;

        /// A sphere with its centre on the view axis, at `depth` from the camera
        struct SliceSphere {
            float depth = 0.0f;
            float radius = 0.0f;
        };

        /// The smallest sphere around the view between the two depths; @p slope is the tangent of the angle between the axis and a corner of the view
        SliceSphere BoundSlice(float nearDepth, float farDepth, float slope) {
            // As far from the near corners as from the far ones, but no further than the far plane of the slice, past which the far ones alone count
            const float depth = std::min((nearDepth + farDepth) * 0.5f * (1.0f + slope * slope), farDepth);
            const float along = farDepth - depth;
            const float across = slope * farDepth;
            return {depth, std::sqrt(along * along + across * across)};
        }

        /// The multiple of @p texel nearest to @p position of the grid that starts at the zero of places, which is at `-origin` from the zero of the
        /// positions
        float SnapToTexel(float position, float texel, double origin) {
            const double step = texel;
            return static_cast<float>(std::floor((position + origin) / step + 0.5) * step - origin);
        }

        /// Whether @p box, in the light's view, lies over the square of half side @p halfSide around @p center
        bool IsOver(const Aabb& box, const Vec3& center, float halfSide) {
            return box.max.x >= center.x - halfSide && box.min.x <= center.x + halfSide && box.max.y >= center.y - halfSide && box.min.y <= center.y + halfSide;
        }

    }  // namespace

    Vec3 ShadowLightUp(const Vec3& direction) {
        return std::abs(direction.y) < kSteepLightY ? kWorldUp : kSteepLightUp;
    }

    ShadowCascades FitShadowCascades(const Camera3D& camera, float aspect, const Vec3& lightDirection, const DirectionalShadow& shadow, Span<const Optional<Aabb>> casterBounds) {
        ShadowCascades result;
        result.count = std::min(shadow.cascades, kMaxShadowCascades);
        if (result.count == 0) {
            return result;
        }
        const Vec3 direction = lightDirection.Normalized();
        // A turn alone, about the zero of the positions: a texel grid in this view then does not depend on where the camera is
        const Mat4 lightView = Mat4::LookAt(Vec3{}, direction, ShadowLightUp(direction));
        // The zero of places in the light's view, negated: in double, since a place may be far past what a float tells apart by a texel
        const auto inLightView = [&lightView, &shadow](size_t row) { return lightView(row, 0) * shadow.origin.x + lightView(row, 1) * shadow.origin.y + lightView(row, 2) * shadow.origin.z; };
        const double originX = inLightView(0);
        const double originY = inLightView(1);
        const Vec3 forward = (camera.target - camera.position).Normalized();
        const float slope = std::tan(camera.fovYRadians * 0.5f) * std::sqrt(1.0f + aspect * aspect);
        const float nearDepth = camera.nearPlane;
        const float farDepth = std::min(shadow.distance, camera.farPlane);
        const float resolution = static_cast<float>(shadow.resolution);
        const float usableTexels = std::max(resolution - 2.0f * (kShadowFilterReachTexels + kSnapPaddingTexels), 1.0f);

        Array<Vec3, kMaxShadowCascades> centers{};  // in the light's view, which looks down -Z
        Array<float, kMaxShadowCascades> halfSides{};
        float depthNear = std::numeric_limits<float>::max();  // along the light
        float depthFar = std::numeric_limits<float>::lowest();
        float sliceNear = nearDepth;
        for (uint32_t i = 0; i < result.count; ++i) {
            const float share = static_cast<float>(i + 1) / static_cast<float>(result.count);
            const float logarithmic = nearDepth * std::pow(farDepth / nearDepth, share);
            const float uniform = nearDepth + (farDepth - nearDepth) * share;
            const float sliceFar = uniform + (logarithmic - uniform) * kLogarithmicShare;
            const SliceSphere sphere = BoundSlice(sliceNear, sliceFar, slope);
            sliceNear = sliceFar;

            halfSides[i] = sphere.radius * resolution / usableTexels;
            const float texel = 2.0f * halfSides[i] / resolution;
            Vec3 center = lightView.TransformPoint(camera.position + forward * sphere.depth);
            center.x = SnapToTexel(center.x, texel, originX);
            center.y = SnapToTexel(center.y, texel, originY);
            centers[i] = center;
            depthNear = std::min(depthNear, -center.z - sphere.radius);
            depthFar = std::max(depthFar, -center.z + sphere.radius);
        }

        const float viewNear = depthNear;
        for (const Optional<Aabb>& bounds : casterBounds) {
            if (!bounds) {
                depthNear = std::min(depthNear, viewNear - kUnknownCasterReach);
                continue;
            }
            const Aabb box = TransformBounds(lightView, *bounds);
            for (uint32_t i = 0; i < result.count; ++i) {
                if (IsOver(box, centers[i], halfSides[i])) {
                    depthNear = std::min(depthNear, -box.max.z);
                    break;
                }
            }
        }
        depthNear -= (depthFar - depthNear) * kDepthPadding;

        result.base = Mat4::Orthographic(-1.0f, 1.0f, -1.0f, 1.0f, depthNear, depthFar) * lightView;
        const float nearestTexel = 2.0f * halfSides[0] / resolution;
        const float nearestBias = std::max(shadow.bias, kShadowFilterReachTexels * nearestTexel);
        for (uint32_t i = 0; i < result.count; ++i) {
            const Vec3& center = centers[i];
            const float halfSide = halfSides[i];
            result.viewProjections[i] = Mat4::Orthographic(center.x - halfSide, center.x + halfSide, center.y - halfSide, center.y + halfSide, depthNear, depthFar) * lightView;
            const float bias = nearestBias * (halfSide / halfSides[0]) / (depthFar - depthNear);
            result.sampling[i] = Vec4(1.0f / halfSide, -center.x / halfSide, -center.y / halfSide, bias);
        }
        return result;
    }

}  // namespace BECore
