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

        /**
         * @brief A map as the steps a point goes through: scaled, sheared, turned, then moved.
         *
         * The shear is the x offset per unit of y, of the scaled point and before the turn.
         */
        struct Parts {
            Vec2 translation;
            float radians = 0.0f;
            Vec2 scale{1.0f, 1.0f};
            float shear = 0.0f;
        };

        Vec2 axisX{1.0f, 0.0f};
        Vec2 axisY{0.0f, 1.0f};
        Vec2 origin;

        [[nodiscard]] constexpr bool operator==(const Affine2D&) const = default;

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

        [[nodiscard]] static constexpr Affine2D Scale(Vec2 factors) {
            return {{factors.x, 0.0f}, {0.0f, factors.y}, {}};
        }

        [[nodiscard]] static constexpr Affine2D ScaleAbout(Vec2 center, Vec2 factors) {
            Affine2D scaling = Scale(factors);
            scaling.origin = center - scaling.TransformPoint(center);
            return scaling;
        }

        [[nodiscard]] static Affine2D Compose(const Parts& parts) {
            const Affine2D shear{{1.0f, 0.0f}, {parts.shear, 1.0f}, {}};
            return Translation(parts.translation) * RotationAbout({}, parts.radians) * shear * Scale(parts.scale);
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
            if (IsSingular()) {
                return std::nullopt;
            }
            const float determinant = Determinant();
            Affine2D inverse{{axisY.y / determinant, -axisX.y / determinant}, {-axisY.x / determinant, axisX.x / determinant}, {}};
            inverse.origin = inverse.TransformDirection(origin) * -1.0f;
            return inverse;
        }

        /**
         * @brief The parts that `Compose` puts back into this map; `nullopt` for a map that `Inverse` calls singular.
         *
         * Many sets of parts give one map, so this is the one with a positive x scale: a mirror is a negative y scale, and parts with a negative x scale
         * come back turned by half a turn. `radians` is within half a turn of zero. A map without turn and shear gives its own numbers back, unrounded.
         */
        [[nodiscard]] Optional<Parts> Decompose() const {
            if (IsSingular()) {
                return std::nullopt;
            }
            const float scaleX = std::hypot(axisX.x, axisX.y);
            const Vec2 heading{axisX.x / scaleX, axisX.y / scaleX};
            // axisY with the turn taken off. Not determinant / scaleX for the y scale: that rounds a map which only scales
            const float along = heading.x * axisY.x + heading.y * axisY.y;
            const float scaleY = heading.x * axisY.y - heading.y * axisY.x;
            return Parts{origin, std::atan2(axisX.y, axisX.x), {scaleX, scaleY}, along / scaleY};
        }

        /// True when the map only moves: both axes are exactly the unit ones
        [[nodiscard]] constexpr bool IsTranslation() const {
            return axisX == Vec2{1.0f, 0.0f} && axisY == Vec2{0.0f, 1.0f};
        }

    private:
        [[nodiscard]] constexpr float Determinant() const {
            return axisX.x * axisY.y - axisY.x * axisX.y;
        }

        [[nodiscard]] bool IsSingular() const {
            const float lengths = (std::abs(axisX.x) + std::abs(axisX.y)) * (std::abs(axisY.x) + std::abs(axisY.y));
            // Negated, so that a value that is not a number counts as singular
            return !(std::abs(Determinant()) > kSingularTolerance * lengths);
        }
    };

}  // namespace BECore
