#pragma once

#include <BECore/Math/Vec3d.h>
#include <BECore/Math/Vec4.h>
#include <cmath>

namespace BECore {

    /// `Vec4` over `double`: a homogeneous point (`w` = 1) or direction (`w` = 0). A separate type, never converted implicitly:
    /// `Vec4d(v)` widens exactly, `ToFloat()` narrows and rounds
    struct Vec4d {
        double x = 0.0;
        double y = 0.0;
        double z = 0.0;
        double w = 0.0;

        constexpr Vec4d() = default;
        constexpr Vec4d(double x_, double y_, double z_, double w_) : x(x_), y(y_), z(z_), w(w_) {}
        constexpr Vec4d(const Vec3d& xyz, double w_) : x(xyz.x), y(xyz.y), z(xyz.z), w(w_) {}
        constexpr explicit Vec4d(const Vec4& v) : x(v.x), y(v.y), z(v.z), w(v.w) {}

        [[nodiscard]] constexpr bool operator==(const Vec4d&) const = default;

        [[nodiscard]] constexpr Vec4 ToFloat() const {
            return {static_cast<float>(x), static_cast<float>(y), static_cast<float>(z), static_cast<float>(w)};
        }

        /// The first three components; `w` is dropped, not divided by
        [[nodiscard]] constexpr Vec3d XYZ() const {
            return {x, y, z};
        }

        [[nodiscard]] constexpr Vec4d operator+(const Vec4d& other) const {
            return {x + other.x, y + other.y, z + other.z, w + other.w};
        }

        [[nodiscard]] constexpr Vec4d operator-(const Vec4d& other) const {
            return {x - other.x, y - other.y, z - other.z, w - other.w};
        }

        [[nodiscard]] constexpr Vec4d operator-() const {
            return {-x, -y, -z, -w};
        }

        [[nodiscard]] constexpr Vec4d operator*(double scale) const {
            return {x * scale, y * scale, z * scale, w * scale};
        }

        [[nodiscard]] constexpr Vec4d operator/(double divisor) const {
            return {x / divisor, y / divisor, z / divisor, w / divisor};
        }

        [[nodiscard]] constexpr double LengthSquared() const {
            return x * x + y * y + z * z + w * w;
        }

        [[nodiscard]] double Length() const {
            return std::sqrt(LengthSquared());
        }

        /// The unit vector with the same direction; a zero vector stays zero (no NaN)
        [[nodiscard]] Vec4d Normalized() const {
            const double length = Length();
            return length > 0.0 ? *this / length : Vec4d{};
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
    };

    [[nodiscard]] constexpr Vec4d operator*(double scale, const Vec4d& v) {
        return v * scale;
    }

    [[nodiscard]] constexpr double Dot(const Vec4d& a, const Vec4d& b) {
        return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    }

    /// Per component, not clamped, like the other `Lerp` overloads (`Animation/Lerp.h`), so a `Vec4d` is `Tweenable`
    [[nodiscard]] inline Vec4d Lerp(const Vec4d& from, const Vec4d& to, double t) {
        return {std::lerp(from.x, to.x, t), std::lerp(from.y, to.y, t), std::lerp(from.z, to.z, t), std::lerp(from.w, to.w, t)};
    }

}  // namespace BECore
