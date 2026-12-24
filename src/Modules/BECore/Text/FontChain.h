#pragma once

#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    class Font;

    /**
     * @brief The fonts one text is laid out and drawn with, the preferred one first: each code point takes its glyph from the first font that has it.
     *
     * A view of at most kMaxFonts fonts: it owns none of them, so the caller keeps every font alive while the chain or a layout made with it is used.
     * The first font is the primary: it gives the line metrics, the spaces and the placeholder of a code point no font has.
     */
    class FontChain {
    public:
        static constexpr size_t kMaxFonts = 4;

        /// A glyph and the font of the chain it belongs to
        struct Glyph {
            uint8_t font = 0;
            uint32_t glyph = 0;
        };

        FontChain() = default;
        /// The chain of one font; empty when the font is not loaded
        explicit FontChain(const Font& font) {
            Add(font);
        }

        /**
         * @brief Appends a font. @p baselineShift moves its glyphs down by that share of the em (up when negative); the primary keeps its baseline,
         * so the shift of the first font is dropped.
         * @return false, with the chain unchanged, when the chain is full, the font is not loaded or it is already in the chain
         */
        bool Add(const Font& font, float baselineShift = 0.0f);

        [[nodiscard]] size_t Size() const {
            return _size;
        }
        [[nodiscard]] bool Empty() const {
            return _size == 0;
        }
        /// @p index is below Size()
        [[nodiscard]] const Font& GetFont(size_t index) const;
        [[nodiscard]] float GetBaselineShift(size_t index) const;
        /// The chain must not be empty
        [[nodiscard]] const Font& Primary() const {
            return GetFont(0);
        }

        /// The glyph of the first font that has @p codePoint; nullopt when none has it. A visible ASCII character whose glyph has no advance (the
        /// letters an icon font spells its ligatures with) is not had by that font
        [[nodiscard]] Optional<Glyph> Find(char32_t codePoint) const;

        /// Find(), and for a code point no font has the placeholder of the primary (Font::ResolveGlyph). The chain must not be empty
        [[nodiscard]] Glyph Resolve(char32_t codePoint) const;

        /// The same fonts (the objects, not their files) in the same order with the same shifts
        bool operator==(const FontChain&) const = default;

    private:
        struct Link {
            const Font* font = nullptr;
            float baselineShift = 0.0f;

            bool operator==(const Link&) const = default;
        };

        Array<Link, kMaxFonts> _links{};
        size_t _size = 0;
    };

}  // namespace BECore
