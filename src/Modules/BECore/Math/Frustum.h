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
