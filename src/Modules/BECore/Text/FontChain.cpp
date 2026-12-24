#include "FontChain.h"

#include <BECore/Text/Font.h>

namespace BECore {

    namespace {

        constexpr char32_t kFirstVisibleAscii = U'!';
        constexpr char32_t kLastVisibleAscii = U'~';

        /// An icon font maps the letters and digits its ligatures are spelled with to glyphs with no ink and no advance: a visible character that takes
        /// no room is not in the font
        bool IsLigatureStub(const Font& font, char32_t codePoint, uint32_t glyph) {
            return codePoint >= kFirstVisibleAscii && codePoint <= kLastVisibleAscii && font.GetAdvance(glyph, 1.0f) <= 0.0f;
        }

    }  // namespace

    bool FontChain::Add(const Font& font, float baselineShift) {
        if (_size == kMaxFonts || font.GetState() != ResourceState::Loaded) {
            return false;
        }
        for (size_t i = 0; i < _size; ++i) {
            if (_links[i].font == &font) {
                return false;
            }
        }
        _links[_size] = {&font, _size == 0 ? 0.0f : baselineShift};
        ++_size;
        return true;
    }

    const Font& FontChain::GetFont(size_t index) const {
        ASSERT(index < _size);
        return *_links[index].font;
    }

    float FontChain::GetBaselineShift(size_t index) const {
        ASSERT(index < _size);
        return _links[index].baselineShift;
    }

    Optional<FontChain::Glyph> FontChain::Find(char32_t codePoint) const {
        for (size_t i = 0; i < _size; ++i) {
            const Font& font = *_links[i].font;
            if (const uint32_t glyph = font.FindGlyph(codePoint); glyph != 0 && !IsLigatureStub(font, codePoint, glyph)) {
                return Glyph{static_cast<uint8_t>(i), glyph};
            }
        }
        return std::nullopt;
    }

    FontChain::Glyph FontChain::Resolve(char32_t codePoint) const {
        if (const Optional<Glyph> found = Find(codePoint)) {
            return *found;
        }
        return Glyph{0, Primary().ResolveGlyph(codePoint)};
    }

}  // namespace BECore
