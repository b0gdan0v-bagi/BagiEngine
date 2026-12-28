#pragma once

#include <BECore/Math/Mat4.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Types/Types.h>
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

    /// A box by its middle and half its size along each axis, the form a plane is tested against
    struct CenterExtents {
        Vec3 center;
        Vec3 half;
    };

    /// Whether the nearest point of @p box is within @p distance of @p from. The distance counts squared, so a caller for which one below 0
    /// reaches nothing checks that itself
    [[nodiscard]] inline bool IsWithin(const Aabb& box, const Vec3& from, float distance) {
        const Vec3 nearest{std::clamp(from.x, box.min.x, box.max.x), std::clamp(from.y, box.min.y, box.max.y), std::clamp(from.z, box.min.z, box.max.z)};
        return (nearest - from).LengthSquared() <= distance * distance;
    }

    /// @p box as its center and half size
    [[nodiscard]] inline CenterExtents CenterExtentsOf(const Aabb& box) {
        return {(box.min + box.max) * 0.5f, (box.max - box.min) * 0.5f};
    }

    /// The axis-aligned box around the box @p local moved by the affine @p matrix, as its center and half size
    [[nodiscard]] inline CenterExtents TransformCenterExtents(const Mat4& matrix, const CenterExtents& local) {
        const auto moved = [&matrix, &local](size_t row) { return matrix(row, 0) * local.center.x + matrix(row, 1) * local.center.y + matrix(row, 2) * local.center.z + matrix(row, 3); };
        // Along each axis the box reaches as far as its three half axes do together
        const auto reach = [&matrix, &local](size_t row) { return std::abs(matrix(row, 0)) * local.half.x + std::abs(matrix(row, 1)) * local.half.y + std::abs(matrix(row, 2)) * local.half.z; };
        return {{moved(0), moved(1), moved(2)}, {reach(0), reach(1), reach(2)}};
    }

    /// The axis-aligned box around @p box moved by the affine @p matrix, as its center and half size
    [[nodiscard]] inline CenterExtents TransformCenterExtents(const Mat4& matrix, const Aabb& box) {
        return TransformCenterExtents(matrix, CenterExtentsOf(box));
    }

    /// The axis-aligned box around @p box moved by the affine @p matrix
    [[nodiscard]] inline Aabb TransformBounds(const Mat4& matrix, const Aabb& box) {
        const CenterExtents moved = TransformCenterExtents(matrix, box);
        return {moved.center - moved.half, moved.center + moved.half};
    }

    /// kLanes boxes side by side, each number of them in a row of its own, so that a loop over the lanes of one plane can be vectorized
    struct AabbBlock {
        static constexpr size_t kLanes = 8;
        using Row = Array<float, kLanes>;

        Row centerX{};
        Row centerY{};
        Row centerZ{};
        Row halfX{};
        Row halfY{};
        Row halfZ{};

        void Set(size_t lane, const CenterExtents& box) {
            centerX[lane] = box.center.x;
            centerY[lane] = box.center.y;
            centerZ[lane] = box.center.z;
            halfX[lane] = box.half.x;
            halfY[lane] = box.half.y;
            halfZ[lane] = box.half.z;
        }

        /// The box of @p lane; after Set() of TransformCenterExtents(), what TransformBounds() answers
        [[nodiscard]] Aabb Get(size_t lane) const {
            const Vec3 center{centerX[lane], centerY[lane], centerZ[lane]};
            const Vec3 half{halfX[lane], halfY[lane], halfZ[lane]};
            return {center - half, center + half};
        }
    };

}  // namespace BECore
