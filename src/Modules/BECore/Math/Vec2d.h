#pragma once

#include <BECore/Math/Vec2.h>
#include <cmath>

namespace BECore {

    /// `Vec2` over `double`, for data that float cannot hold (scientific values, large coordinates); a separate type, never converted
    /// implicitly: `Vec2d(v)` widens exactly, `ToFloat()` narrows and rounds
    struct Vec2d {
        double x = 0.0;
        double y = 0.0;

        constexpr Vec2d() = default;
        constexpr Vec2d(double x_, double y_) : x(x_), y(y_) {}
        constexpr explicit Vec2d(const Vec2& v) : x(v.x), y(v.y) {}

        [[nodiscard]] constexpr bool operator==(const Vec2d&) const = default;

        [[nodiscard]] constexpr Vec2 ToFloat() const {
            return {static_cast<float>(x), static_cast<float>(y)};
        }

        [[nodiscard]] constexpr Vec2d operator+(const Vec2d& other) const {
            return {x + other.x, y + other.y};
        }

        [[nodiscard]] constexpr Vec2d operator-(const Vec2d& other) const {
            return {x - other.x, y - other.y};
        }

        [[nodiscard]] constexpr Vec2d operator*(double scale) const {
            return {x * scale, y * scale};
        }

        /// False for a NaN or an infinity in either component
        [[nodiscard]] bool IsFinite() const {
            return std::isfinite(x) && std::isfinite(y);
        }

        template <typename Serializer>
        void Serialize(Serializer& s) const {
            s.WriteAttribute("x", x);
            s.WriteAttribute("y", y);
        }

        template <typename Deserializer>
        void Deserialize(Deserializer& d) {
            d.ReadAttribute("x", x);
            d.ReadAttribute("y", y);
        }

        template <typename Visitor>
        bool VisitProperties(Visitor& v) {
            bool changed = false;
            changed |= v.Visit("x", x);
            changed |= v.Visit("y", y);
            return changed;
        }
    };

    /// Per component, not clamped, like the other `Lerp` overloads (`Animation/Lerp.h`), so a `Vec2d` is `Tweenable`
    [[nodiscard]] inline Vec2d Lerp(const Vec2d& from, const Vec2d& to, double t) {
        return {std::lerp(from.x, to.x, t), std::lerp(from.y, to.y, t)};
    }

}  // namespace BECore
