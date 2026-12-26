#pragma once

#include <BECore/Resource/ResourceHandle.h>
#include <BECore/Text/Font.h>
#include <BECore/Text/FontChain.h>
#include <BECore/Text/TextRenderer.h>
#include <BECore/Text/TextSettings.h>

namespace BECore {

    class IRenderer;

    /**
     * @brief The loaded fonts of one text: the files of a FontChainPaths, kept alive, and the FontChain over them.
     *
     * Kept by the text that draws with them, one per text. Main thread only.
     */
    class TextFonts {
    public:
        /**
         * @brief Loads the files of @p paths through the resource cache, in place of the fonts held.
         *
         * A fallback that does not load is logged and left out; the caller logs a primary that does not, which leaves the chain empty. A layout or a cache made
         * with the chain held before is invalid from here on.
         * @return false when the primary did not load
         */
        bool Load(const FontChainPaths& paths);

        /// What the last Load() was given, whether it loaded or not
        [[nodiscard]] const FontChainPaths& GetPaths() const {
            return _paths;
        }
        [[nodiscard]] const FontChain& GetChain() const {
            return _chain;
        }
        /// The first font of the chain, null when the chain is empty
        [[nodiscard]] Font* GetPrimary() const {
            return _fonts[0].Get();
        }
        /// Grows with every Load(), for what is made from the fonts and kept: another font can take the address of a released one
        [[nodiscard]] uint32_t GetLoadCount() const {
            return _loadCount;
        }

        /// The atlases of FontAtlasLibrary of the fonts in @p fontMask (TextLayoutResult::fontMask) at @p pixelSize; with @p outlinePixels above 0 the outline atlases too
        [[nodiscard]] TextAtlases GetAtlases(IRenderer& renderer, uint8_t fontMask, int pixelSize, int outlinePixels = 0) const;

    private:
        FontChainPaths _paths;
        Array<ResourceHandle<Font>, FontChain::kMaxFonts> _fonts;  // by index of the chain
        FontChain _chain;                                          // views of _fonts
        uint32_t _loadCount = 0;
    };

}  // namespace BECore
