#pragma once

#include <BECore/Math/Aabb.h>
#include <BECore/Math/Mat4.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Math/Vec4.h>
#include <BECore/Types/Types.h>
#include <cmath>

namespace BECore {

    /// The volume a `projection * view` keeps, as six planes, for culling boxes and spheres. The projection may be a perspective or an orthographic one
    class Frustum {
    public:
        [[nodiscard]] static Frustum FromViewProjection(const Mat4& viewProjection) {
            const Mat4 rows = viewProjection.Transposed();
            const Vec4 x = rows.Column(0);
            const Vec4 y = rows.Column(1);
            const Vec4 z = rows.Column(2);
            const Vec4 w = rows.Column(3);
            // A point is kept when -w <= x <= w, -w <= y <= w and 0 <= z <= w: depth begins at 0, so the near plane is z alone
            Frustum frustum;
            frustum._planes = {w + x, w - x, w + y, w - y, z, w - z};
            return frustum;
        }

        /**
         * @brief False only when the whole of @p box is outside one of the planes.
         *
         * So a box that is kept may still be outside, near a corner of the volume. A box with a NaN is kept.
         */
        [[nodiscard]] bool Intersects(const Aabb& box) const {
            // By the center and the half size: a NaN anywhere in the box reaches the distance of every plane, and no comparison holds for it
            const Vec3 center = (box.min + box.max) * 0.5f;
            const Vec3 half = (box.max - box.min) * 0.5f;
            for (const Vec4& plane : _planes) {
                const float reach = std::abs(plane.x) * half.x + std::abs(plane.y) * half.y + std::abs(plane.z) * half.z;
                if (Dot(plane.XYZ(), center) + plane.w + reach < 0.0f) {
                    return false;
                }
            }
            return true;
        }

        /**
         * @brief Intersects() of every lane of @p boxes at once: bit i of the answer is the answer for lane i.
         *
         * A lane with a NaN is kept, so that is what a lane without a box holds.
         */
        [[nodiscard]] uint32_t IntersectsEach(const AabbBlock& boxes) const {
            Array<uint32_t, AabbBlock::kLanes> outside{};
            for (const Vec4& plane : _planes) {
                const Vec3 reachPerHalf{std::abs(plane.x), std::abs(plane.y), std::abs(plane.z)};
                // No branch in here: that is what lets the compiler take several lanes at a time
                for (size_t i = 0; i < AabbBlock::kLanes; ++i) {
                    const float distance = plane.x * boxes.centerX[i] + plane.y * boxes.centerY[i] + plane.z * boxes.centerZ[i] + plane.w;
                    const float reach = reachPerHalf.x * boxes.halfX[i] + reachPerHalf.y * boxes.halfY[i] + reachPerHalf.z * boxes.halfZ[i];
                    outside[i] |= static_cast<uint32_t>(distance + reach < 0.0f);
                }
            }
            uint32_t kept = 0;
            for (size_t i = 0; i < AabbBlock::kLanes; ++i) {
                kept |= (outside[i] ^ 1u) << i;
            }
            return kept;
        }

        /**
         * @brief Whether the whole of @p box is inside every plane, so that every box within it is kept by Intersects() without a test.
         *
         * False for a box with a NaN or an infinite end: unlike Intersects(), an uncertain answer here must be no.
         */
        [[nodiscard]] bool Contains(const Aabb& box) const {
            const Vec3 center = (box.min + box.max) * 0.5f;
            const Vec3 half = (box.max - box.min) * 0.5f;
            for (const Vec4& plane : _planes) {
                const float reach = std::abs(plane.x) * half.x + std::abs(plane.y) * half.y + std::abs(plane.z) * half.z;
                // Not `< 0`: a NaN must answer no
                if (!(Dot(plane.XYZ(), center) + plane.w - reach >= 0.0f)) {
                    return false;
                }
            }
            return true;
        }

        /**
         * @brief Whether the whole of what @p viewProjection keeps is inside this volume.
         *
         * False when the matrix has no inverse or a corner of what it keeps is not a number.
         */
        [[nodiscard]] bool Contains(const Mat4& viewProjection) const {
            const Optional<Mat4> toWorld = viewProjection.Inverse();
            if (!toWorld) {
                return false;
            }
            // Both volumes are convex, so the corners answer for all of the inner one. The bits of a corner pick its end of each clip axis
            constexpr uint32_t kCornerCount = 8;
            for (uint32_t corner = 0; corner < kCornerCount; ++corner) {
                const Vec4 point = *toWorld * Vec4((corner & 1u) != 0 ? 1.0f : -1.0f, (corner & 2u) != 0 ? 1.0f : -1.0f, (corner & 4u) != 0 ? 1.0f : 0.0f, 1.0f);
                // A corner at infinity has no place to test
                if (!(point.w > 0.0f)) {
                    return false;
                }
                const Vec3 place = point.XYZ() / point.w;
                for (const Vec4& plane : _planes) {
                    // Not `< 0`: a NaN must answer no
                    if (!(Dot(plane.XYZ(), place) + plane.w >= 0.0f)) {
                        return false;
                    }
                }
            }
            return true;
        }

        /// The same for a sphere: false only when the whole of it is outside one of the planes; one with a NaN is kept
        [[nodiscard]] bool Intersects(const Vec3& center, float radius) const {
            for (const Vec4& plane : _planes) {
                // The planes are not unit, so the radius is measured in their length
                if (Dot(plane.XYZ(), center) + plane.w + radius * plane.XYZ().Length() < 0.0f) {
                    return false;
                }
            }
            return true;
        }

    private:
        Array<Vec4, 6> _planes{};  ///< a point p is on the inner side of a plane when dot(xyz, p) + w >= 0
    };

}  // namespace BECore
