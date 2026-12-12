#pragma once

#include <BECore/Math/Mat4.h>
#include <BECore/Math/Vec3.h>
#include <algorithm>
#include <cmath>

namespace BECore {

    /// An axis-aligned box; `min` is not above `max` along any axis
    struct Aabb {
        Vec3 min;
        Vec3 max;

        /// Grows the box until it holds @p point
        constexpr void Extend(const Vec3& point) {
            min = {std::min(min.x, point.x), std::min(min.y, point.y), std::min(min.z, point.z)};
            max = {std::max(max.x, point.x), std::max(max.y, point.y), std::max(max.z, point.z)};
        }

        /// Grows the box until it holds @p box
        constexpr void Extend(const Aabb& box) {
            Extend(box.min);
            Extend(box.max);
        }
    };

    /// The axis-aligned box around @p box moved by the affine @p matrix
    [[nodiscard]] inline Aabb TransformBounds(const Mat4& matrix, const Aabb& box) {
        const Vec3 center = matrix.TransformPoint((box.min + box.max) * 0.5f);
        const Vec3 half = (box.max - box.min) * 0.5f;
        // Along each axis the box reaches as far as its three half axes do together
        const auto reach = [&matrix, &half](size_t row) { return std::abs(matrix(row, 0)) * half.x + std::abs(matrix(row, 1)) * half.y + std::abs(matrix(row, 2)) * half.z; };
        const Vec3 around{reach(0), reach(1), reach(2)};
        return {center - around, center + around};
    }

}  // namespace BECore
