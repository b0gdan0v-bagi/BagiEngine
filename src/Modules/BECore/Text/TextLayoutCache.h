#pragma once

#include <BECore/Text/FontChain.h>
#include <BECore/Text/TextLayout.h>

namespace BECore {

    /**
     * @brief Keeps the last TextLayoutResult of a text so that a draw which asks for the same thing again does not lay it out again.
     *
     * One cache per text (a TextComponent, a UITextComponent). The key is the font chain, the text and every option; any change makes a new layout on the next Get().
     */
    class TextLayoutCache {
    public:
        /// The layout of @p utf8 with @p options in @p chain. The reference stays valid until the next Get() or Reset()
        [[nodiscard]] const TextLayoutResult& Get(const FontChain& chain, StringView utf8, const TextLayoutOptions& options);
        [[nodiscard]] const TextLayoutResult& Get(const Font& font, StringView utf8, const TextLayoutOptions& options) {
            return Get(FontChain(font), utf8, options);
        }

        /// Forgets the layout: call it when the font was loaded again, since a new font can sit at the address of the old one
        void Reset();

        /// How many layouts were made
        [[nodiscard]] uint32_t GetLayoutCount() const {
            return _layoutCount;
        }

        /// The layout that the last Get() returned (empty before the first one)
        [[nodiscard]] const TextLayoutResult& GetLast() const {
            return _layout;
        }

    private:
        FontChain _chain;
        String _text;
        TextLayoutOptions _options;
        TextLayoutResult _layout;
        uint32_t _layoutCount = 0;
    };

}  // namespace BECore
