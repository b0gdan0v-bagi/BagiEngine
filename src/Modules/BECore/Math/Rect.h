#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/Types/Types.h>
#include <algorithm>

namespace BECore {

    struct Rect {
        float x = 0.0f;
        float y = 0.0f;
        float w = 0.0f;
        float h = 0.0f;

        constexpr Rect() = default;
        constexpr Rect(float x_, float y_, float w_, float h_) : x(x_), y(y_), w(w_), h(h_) {}

        [[nodiscard]] constexpr bool IsEmpty() const {
            return w == 0.0f || h == 0.0f;
        }

        /// The left and top edges are inside, the right and bottom ones outside, so tiles that touch share no point. @p reach grows the rect on every side
        [[nodiscard]] constexpr bool Contains(Vec2 point, float reach = 0.0f) const {
            return point.x >= x - reach && point.x < x + w + reach && point.y >= y - reach && point.y < y + h + reach;
        }

        /// As `Contains()` with all four edges inside. An empty rect still holds the points of its edges: whether that counts is the caller's business
        [[nodiscard]] constexpr bool ContainsClosed(Vec2 point, float reach = 0.0f) const {
            return point.x >= x - reach && point.x <= x + w + reach && point.y >= y - reach && point.y <= y + h + reach;
        }

        /// Top-left, top-right, bottom-right, bottom-left
        [[nodiscard]] constexpr Array<Vec2, 4> Corners() const {
            return {Vec2{x, y}, Vec2{x + w, y}, Vec2{x + w, y + h}, Vec2{x, y + h}};
        }

        /// The common part. Without an overlap on an axis its size there is 0, never negative, so the result `IsEmpty()`
        [[nodiscard]] constexpr Rect Intersection(const Rect& other) const {
            const float left = std::max(x, other.x);
            const float top = std::max(y, other.y);
            const float right = std::min(x + w, other.x + other.w);
            const float bottom = std::min(y + h, other.y + other.h);
            return {left, top, std::max(right - left, 0.0f), std::max(bottom - top, 0.0f)};
        }

        [[nodiscard]] constexpr bool operator==(const Rect&) const = default;

        template <typename Serializer>
        void Serialize(Serializer& s) const {
            s.WriteAttribute("x", x);
            s.WriteAttribute("y", y);
            s.WriteAttribute("w", w);
            s.WriteAttribute("h", h);
        }

        template <typename Deserializer>
        void Deserialize(Deserializer& d) {
            d.ReadAttribute("x", x);
            d.ReadAttribute("y", y);
            d.ReadAttribute("w", w);
            d.ReadAttribute("h", h);
        }

        template <typename Visitor>
        bool VisitProperties(Visitor& v) {
            bool changed = false;
            changed |= v.Visit("x", x);
            changed |= v.Visit("y", y);
            changed |= v.Visit("w", w);
            changed |= v.Visit("h", h);
            return changed;
        }
    };

}  // namespace BECore
