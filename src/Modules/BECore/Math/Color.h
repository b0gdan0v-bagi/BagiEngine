#pragma once

#include <BECore/Types/Types.h>

namespace BECore {

    /**
     * @brief Lightweight POD color type (4 bytes, no vtable, no reflection overhead)
     *
     * Use this for performance-critical code, arrays, or when reflection is not needed.
     */
    struct Color {
        unsigned char r = 0;
        unsigned char g = 0;
        unsigned char b = 0;
        unsigned char a = 0;

        constexpr Color() = default;
        constexpr Color(unsigned char r_, unsigned char g_, unsigned char b_, unsigned char a_) : r(r_), g(g_), b(b_), a(a_) {}

        /// The color of a text `r,g,b,a`: four whole decimal numbers 0..255, spaces around each allowed; nullopt for any other text
        static Optional<Color> ParseColorFromString(StringView data);

        template <typename Serializer>
        void Serialize(Serializer& s) const {
            s.WriteAttribute("r", r);
            s.WriteAttribute("g", g);
            s.WriteAttribute("b", b);
            s.WriteAttribute("a", a);
        }

        template <typename Deserializer>
        void Deserialize(Deserializer& d) {
            d.ReadAttribute("r", r);
            d.ReadAttribute("g", g);
            d.ReadAttribute("b", b);
            d.ReadAttribute("a", a);
        }

        template <typename Visitor>
        bool VisitProperties(Visitor& v) {
            bool changed = false;
            changed |= v.Visit("r", r);
            changed |= v.Visit("g", g);
            changed |= v.Visit("b", b);
            changed |= v.Visit("a", a);
            return changed;
        }
    };

    /// Whether two colors have the same four channels (Color has no `operator==`)
    [[nodiscard]] constexpr bool ColorsEqual(const Color& a, const Color& b) {
        return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
    }

    /// Whether the colour paints anything: its alpha is above zero
    [[nodiscard]] constexpr bool HasAlpha(const Color& color) {
        return color.a > 0;
    }

    /// Each channel is the product over 255, rounded: 255 x 255 is 255, 255 x 128 is 128, 200 x 128 is 100
    [[nodiscard]] constexpr Color Multiply(Color a, Color b) {
        constexpr unsigned kMaxChannel = 255;
        const auto channel = [](unsigned left, unsigned right) { return static_cast<unsigned char>((left * right + kMaxChannel / 2) / kMaxChannel); };
        return {channel(a.r, b.r), channel(a.g, b.g), channel(a.b, b.b), channel(a.a, b.a)};
    }

}  // namespace BECore
