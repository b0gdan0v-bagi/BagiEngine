#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/Types/Types.h>
#include <cmath>

namespace BECore {

    /**
     * @brief A 2D affine map, written as the images of the two unit axes and of the origin. `a * b` applies `b` first, as `Mat4` and `Quat` do.
     *
     * A default-constructed map is the identity. Angles are radians, and a positive one takes +X toward +Y (clockwise on a screen whose y points down).
     * It is built from the values of a node and never stored in a config, so it has no `Serialize`.
     */
    struct Affine2D {
        /// A determinant this small against the lengths of the axes is a map that flattens the plane, whatever its overall scale
        static constexpr float kSingularTolerance = 1e-6f;

        Vec2 axisX{1.0f, 0.0f};
        Vec2 axisY{0.0f, 1.0f};
        Vec2 origin;

        [[nodiscard]] static constexpr Affine2D Identity() {
            return {};
        }

        [[nodiscard]] static constexpr Affine2D Translation(Vec2 offset) {
            return {{1.0f, 0.0f}, {0.0f, 1.0f}, offset};
        }

        [[nodiscard]] static Affine2D RotationAbout(Vec2 center, float radians) {
            const float sine = std::sin(radians);
            const float cosine = std::cos(radians);
            Affine2D turn{{cosine, sine}, {-sine, cosine}, {}};
            turn.origin = center - turn.TransformPoint(center);
            return turn;
        }

        [[nodiscard]] constexpr Vec2 TransformPoint(Vec2 point) const {
            return TransformDirection(point) + origin;
        }

        /// @p direction is not moved by the origin
        [[nodiscard]] constexpr Vec2 TransformDirection(Vec2 direction) const {
            return axisX * direction.x + axisY * direction.y;
        }

        [[nodiscard]] constexpr Affine2D operator*(const Affine2D& other) const {
            return {TransformDirection(other.axisX), TransformDirection(other.axisY), TransformPoint(other.origin)};
        }

        /// `nullopt` for a singular map: an axis of zero length, two parallel axes, or a value that is not a number
        [[nodiscard]] Optional<Affine2D> Inverse() const {
            const float determinant = axisX.x * axisY.y - axisY.x * axisX.y;
            const float lengths = (std::abs(axisX.x) + std::abs(axisX.y)) * (std::abs(axisY.x) + std::abs(axisY.y));
            if (!(std::abs(determinant) > kSingularTolerance * lengths)) {
                return std::nullopt;
            }
            Affine2D inverse{{axisY.y / determinant, -axisX.y / determinant}, {-axisY.x / determinant, axisX.x / determinant}, {}};
            inverse.origin = inverse.TransformDirection(origin) * -1.0f;
            return inverse;
        }

        /// True when the map only moves: both axes are exactly the unit ones
        [[nodiscard]] constexpr bool IsTranslation() const {
            return axisX == Vec2{1.0f, 0.0f} && axisY == Vec2{0.0f, 1.0f};
        }
    };

}  // namespace BECore
