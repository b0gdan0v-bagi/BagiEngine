#pragma once

#include <BECore/Math/Vec3.h>
#include <cmath>

namespace BECore {

    /// `Vec3` over `double`: the same right-handed, Y up conventions (`Math/CLAUDE.md`). A separate type, never converted implicitly:
    /// `Vec3d(v)` widens exactly, `ToFloat()` narrows and rounds
    struct Vec3d {
        double x = 0.0;
        double y = 0.0;
        double z = 0.0;

        constexpr Vec3d() = default;
        constexpr Vec3d(double x_, double y_, double z_) : x(x_), y(y_), z(z_) {}
        constexpr explicit Vec3d(const Vec3& v) : x(v.x), y(v.y), z(v.z) {}

        [[nodiscard]] constexpr bool operator==(const Vec3d&) const = default;

        [[nodiscard]] constexpr Vec3 ToFloat() const {
            return {static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)};
        }

        [[nodiscard]] constexpr Vec3d operator+(const Vec3d& other) const {
            return {x + other.x, y + other.y, z + other.z};
        }

        [[nodiscard]] constexpr Vec3d operator-(const Vec3d& other) const {
            return {x - other.x, y - other.y, z - other.z};
        }

        [[nodiscard]] constexpr Vec3d operator-() const {
            return {-x, -y, -z};
        }

        [[nodiscard]] constexpr Vec3d operator*(double scale) const {
            return {x * scale, y * scale, z * scale};
        }

        [[nodiscard]] constexpr Vec3d operator/(double divisor) const {
            return {x / divisor, y / divisor, z / divisor};
        }

        [[nodiscard]] constexpr double LengthSquared() const {
            return x * x + y * y + z * z;
        }

        [[nodiscard]] double Length() const {
            return std::sqrt(LengthSquared());
        }

        /// The unit vector with the same direction; a zero vector stays zero (no NaN)
        [[nodiscard]] Vec3d Normalized() const {
            const double length = Length();
            return length > 0.0 ? *this / length : Vec3d{};
        }

        template <typename Serializer>
        void Serialize(Serializer& s) const {
            s.WriteAttribute("x", x);
            s.WriteAttribute("y", y);
            s.WriteAttribute("z", z);
        }

        template <typename Deserializer>
        void Deserialize(Deserializer& d) {
            d.ReadAttribute("x", x);
            d.ReadAttribute("y", y);
            d.ReadAttribute("z", z);
        }

        template <typename Visitor>
        bool VisitProperties(Visitor& v) {
            bool changed = false;
            changed |= v.Visit("x", x);
            changed |= v.Visit("y", y);
            changed |= v.Visit("z", z);
            return changed;
        }
    };

    [[nodiscard]] constexpr Vec3d operator*(double scale, const Vec3d& v) {
        return v * scale;
    }

    [[nodiscard]] constexpr double Dot(const Vec3d& a, const Vec3d& b) {
        return a.x * b.x + a.y * b.y + a.z * b.z;
    }

    /// Right-handed: `Cross(X, Y) == Z`
    [[nodiscard]] constexpr Vec3d Cross(const Vec3d& a, const Vec3d& b) {
        return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
    }

    /// Per component, not clamped, like the other `Lerp` overloads (`Animation/Lerp.h`), so a `Vec3d` is `Tweenable`
    [[nodiscard]] inline Vec3d Lerp(const Vec3d& from, const Vec3d& to, double t) {
        return {std::lerp(from.x, to.x, t), std::lerp(from.y, to.y, t), std::lerp(from.z, to.z, t)};
    }

}  // namespace BECore
