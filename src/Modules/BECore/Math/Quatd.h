#pragma once

#include <BECore/Math/Mat4d.h>
#include <BECore/Math/Quat.h>
#include <BECore/Math/Vec3d.h>
#include <cmath>

namespace BECore {

    /**
     * @brief A rotation as a unit quaternion `{x, y, z, w}` (`w` is the scalar part), Hamilton product, right-handed.
     *
     * `Quat` over `double`, a separate type: `Quatd(q)` widens exactly, `ToFloat()` narrows and rounds (a narrowed unit quaternion is
     * unit to float precision only). `a * b` applies `b` first, like `Mat4d`. A default-constructed quaternion is the identity. `q` and `-q`
     * are the same rotation but not equal (`operator==` compares the components).
     *
     * Euler angles are a `Vec3d` of radians, each about the axis its component names (x pitch, y yaw, z roll), applied as `Ry * Rx * Rz`:
     * roll first, then pitch, then yaw.
     */
    struct Quatd {
        double x = 0.0;
        double y = 0.0;
        double z = 0.0;
        double w = 1.0;

        constexpr Quatd() = default;
        constexpr Quatd(double x_, double y_, double z_, double w_) : x(x_), y(y_), z(z_), w(w_) {}

        constexpr explicit Quatd(const Quat& q) : x(q.x), y(q.y), z(q.z), w(q.w) {}

        [[nodiscard]] constexpr Quat ToFloat() const {
            return {static_cast<float>(x), static_cast<float>(y), static_cast<float>(z), static_cast<float>(w)};
        }

        [[nodiscard]] static constexpr Quatd Identity() {
            return {};
        }

        /// A turn of @p radians about @p axis (counter-clockwise looking against the axis, right-handed); a zero axis gives the identity
        [[nodiscard]] static Quatd FromAxisAngle(const Vec3d& axis, double radians) {
            const Vec3d unitAxis = axis.Normalized();
            if (unitAxis == Vec3d{}) {
                return {};
            }
            const double half = radians * 0.5;
            const double s = std::sin(half);
            return {unitAxis.x * s, unitAxis.y * s, unitAxis.z * s, std::cos(half)};
        }

        [[nodiscard]] static Quatd FromEuler(const Vec3d& radians) {
            return FromAxisAngle({0.0, 1.0, 0.0}, radians.y) * FromAxisAngle({1.0, 0.0, 0.0}, radians.x) * FromAxisAngle({0.0, 0.0, 1.0}, radians.z);
        }

        /**
         * @brief The Euler angles of this (unit) quaternion: pitch in -pi/2..pi/2, yaw and roll in -pi..pi.
         *
         * At pitch +-pi/2 only the difference (or the sum) of yaw and roll is defined: the roll is 0 and the yaw carries the whole turn.
         */
        [[nodiscard]] Vec3d ToEuler() const {
            const Mat4d m = ToMat4();
            const double cosPitch = std::hypot(m(1, 0), m(1, 1));
            const double roll = cosPitch > kEulerPoleCosine ? std::atan2(m(1, 0), m(1, 1)) : 0.0;
            // The yaw is taken against the roll found above, so it stays accurate close to the pole, where its own matrix terms are mostly rounding
            const double sinRoll = std::sin(roll);
            const double cosRoll = std::cos(roll);
            const double yaw = std::atan2(sinRoll * m(2, 1) - cosRoll * m(2, 0), cosRoll * m(0, 0) - sinRoll * m(0, 1));
            return {std::atan2(-m(1, 2), cosPitch), yaw, roll};
        }

        [[nodiscard]] constexpr bool operator==(const Quatd&) const = default;

        /// Hamilton product: the rotation `other` first, then `*this`
        [[nodiscard]] constexpr Quatd operator*(const Quatd& other) const {
            return {w * other.x + x * other.w + y * other.z - z * other.y, w * other.y - x * other.z + y * other.w + z * other.x, w * other.z + x * other.y - y * other.x + z * other.w,
                    w * other.w - x * other.x - y * other.y - z * other.z};
        }

        /// The unit quaternion of the same rotation; a zero quaternion gives the identity
        [[nodiscard]] Quatd Normalized() const {
            const double length = std::sqrt(x * x + y * y + z * z + w * w);
            if (length <= 0.0) {
                return {};
            }
            return {x / length, y / length, z / length, w / length};
        }

        /// @p v turned by this (unit) quaternion; the same as `ToMat4().TransformDirection(v)`, without building the matrix
        [[nodiscard]] constexpr Vec3d Rotate(const Vec3d& v) const {
            const Vec3d axisPart{x, y, z};
            const Vec3d t = Cross(axisPart, v) * 2.0;
            return v + t * w + Cross(axisPart, t);
        }

        /// The rotation matrix of this (unit) quaternion, with no translation
        [[nodiscard]] constexpr Mat4d ToMat4() const {
            Mat4d result;
            result(0, 0) = 1.0 - 2.0 * (y * y + z * z);
            result(0, 1) = 2.0 * (x * y - z * w);
            result(0, 2) = 2.0 * (x * z + y * w);
            result(1, 0) = 2.0 * (x * y + z * w);
            result(1, 1) = 1.0 - 2.0 * (x * x + z * z);
            result(1, 2) = 2.0 * (y * z - x * w);
            result(2, 0) = 2.0 * (x * z - y * w);
            result(2, 1) = 2.0 * (y * z + x * w);
            result(2, 2) = 1.0 - 2.0 * (x * x + y * y);
            return result;
        }

        template <typename Serializer>
        void Serialize(Serializer& s) const {
            s.WriteAttribute("x", x);
            s.WriteAttribute("y", y);
            s.WriteAttribute("z", z);
            s.WriteAttribute("w", w);
        }

        template <typename Deserializer>
        void Deserialize(Deserializer& d) {
            d.ReadAttribute("x", x);
            d.ReadAttribute("y", y);
            d.ReadAttribute("z", z);
            d.ReadAttribute("w", w);
        }

        template <typename Visitor>
        bool VisitProperties(Visitor& v) {
            bool changed = false;
            changed |= v.Visit("x", x);
            changed |= v.Visit("y", y);
            changed |= v.Visit("z", z);
            changed |= v.Visit("w", w);
            return changed;
        }

    private:
        /// A cosine of the pitch this small is the pole: there the terms that would give the roll are rounding noise
        static constexpr double kEulerPoleCosine = 1e-12;
    };

    [[nodiscard]] constexpr double Dot(const Quatd& a, const Quatd& b) {
        return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    }

    /// The inverse rotation of a unit quaternion
    [[nodiscard]] constexpr Quatd Conjugate(const Quatd& q) {
        return {-q.x, -q.y, -q.z, q.w};
    }

    namespace Details {
        inline constexpr double kQuatdSlerpLinearThreshold = 0.9999999999;  ///< above this dot product two quaternions are so close that the sine of the angle between them is unreliable
    }  // namespace Details

    /**
     * @brief The rotation a fraction @p t of the way from @p from to @p to along the shortest arc (constant angular speed).
     *
     * `q` and `-q` are one rotation, so when the dot product is negative @p to is negated first (the long way round is never taken). Nearly equal
     * quaternions use the normalized linear interpolation. @p t is not clamped. Both inputs must be unit quaternions.
     */
    [[nodiscard]] inline Quatd Slerp(const Quatd& from, const Quatd& to, double t) {
        double cosAngle = Dot(from, to);
        Quatd target = to;
        if (cosAngle < 0.0) {
            cosAngle = -cosAngle;
            target = {-to.x, -to.y, -to.z, -to.w};
        }

        double fromWeight = 1.0 - t;
        double toWeight = t;
        if (cosAngle <= Details::kQuatdSlerpLinearThreshold) {
            const double angle = std::acos(cosAngle);
            const double sinAngle = std::sin(angle);
            fromWeight = std::sin((1.0 - t) * angle) / sinAngle;
            toWeight = std::sin(t * angle) / sinAngle;
        }
        return Quatd{from.x * fromWeight + target.x * toWeight, from.y * fromWeight + target.y * toWeight, from.z * fromWeight + target.z * toWeight, from.w * fromWeight + target.w * toWeight}
            .Normalized();
    }

    /// `Slerp` as the `Lerp` of a tween (`Animation/Lerp.h`). The ends are the arguments themselves: `Slerp` normalizes and may negate @p to,
    /// and a finished tween must leave exactly what it was given
    [[nodiscard]] inline Quatd Lerp(const Quatd& from, const Quatd& to, double t) {
        if (t == 0.0) {
            return from;
        }
        if (t == 1.0) {
            return to;
        }
        return Slerp(from, to, t);
    }

}  // namespace BECore
