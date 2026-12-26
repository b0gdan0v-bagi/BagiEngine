#include "TextLayoutCache.h"

namespace BECore {

    namespace {

        bool SameOptions(const TextLayoutOptions& a, const TextLayoutOptions& b) {
            return a.fontSize == b.fontSize && a.maxWidth == b.maxWidth && a.maxHeight == b.maxHeight && a.align == b.align && a.lineSpacing == b.lineSpacing && a.wrap == b.wrap &&
                   a.overflow == b.overflow && a.minFontSize == b.minFontSize;
        }

    }  // namespace

    const TextLayoutResult& TextLayoutCache::Get(const FontChain& chain, StringView utf8, const TextLayoutOptions& options) {
        const bool same = _chain == chain && SameOptions(_options, options) && StringView(_text) == utf8;
        if (!same) {
            TextLayout::Layout(chain, utf8, options, _layout);
            _chain = chain;
            _text.assign(utf8.data(), utf8.size());
            _options = options;
            ++_layoutCount;
        }
        return _layout;
    }

    void TextLayoutCache::Reset() {
        _chain = {};
        _text.clear();
        _layout.Clear();  // the capacity stays: the next text is about as long
    }

}  // namespace BECore
