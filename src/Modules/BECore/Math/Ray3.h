#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/Types/Types.h>
#include <algorithm>
#include <cmath>
#include <limits>

namespace BECore {

    /// A half line from `origin` along `direction`, which need not be a unit vector: a parameter counts in lengths of it, so an affine map of
    /// both keeps the parameter of every point
    struct Ray3 {
        Vec3 origin;
        Vec3 direction;  ///< not zero

        [[nodiscard]] constexpr Vec3 PointAt(float t) const {
            return origin + direction * t;
        }

        /**
         * @brief The parameter at which the line of the ray enters the box from -@p halfExtents to @p halfExtents; a half extent of 0 makes it
         * a rectangle.
         *
         * Empty when the line misses the box, or the whole box is behind the origin. Negative when the origin is inside.
         */
        [[nodiscard]] Optional<float> EnterBox(const Vec3& halfExtents) const {
            float enter = -std::numeric_limits<float>::infinity();
            float leave = std::numeric_limits<float>::infinity();
            const auto clipToSlab = [&enter, &leave](float from, float step, float half) {
                if (step == 0.0f) {
                    return std::abs(from) <= half;
                }
                const float first = (-half - from) / step;
                const float second = (half - from) / step;
                enter = std::max(enter, std::min(first, second));
                leave = std::min(leave, std::max(first, second));
                return enter <= leave;
            };
            if (!clipToSlab(origin.x, direction.x, halfExtents.x) || !clipToSlab(origin.y, direction.y, halfExtents.y) || !clipToSlab(origin.z, direction.z, halfExtents.z) || leave < 0.0f) {
                return std::nullopt;
            }
            return enter;
        }
    };

}  // namespace BECore
