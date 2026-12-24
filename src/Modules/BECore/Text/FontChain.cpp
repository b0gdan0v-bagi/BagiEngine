#include "FontChain.h"

#include <BECore/Text/Font.h>

namespace BECore {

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
            if (const uint32_t glyph = _links[i].font->FindGlyph(codePoint); glyph != 0) {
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
