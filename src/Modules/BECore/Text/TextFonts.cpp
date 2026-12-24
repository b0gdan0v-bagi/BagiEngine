#include "TextFonts.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Text/FontAtlasLibrary.h>

namespace BECore {

    bool TextFonts::Load(const FontChainPaths& paths) {
        _paths = paths;
        _chain = {};
        _fonts = {};
        ++_loadCount;
        for (size_t i = 0; i < paths.size; ++i) {
            const FontChainEntry& entry = paths.fonts[i];
            ResourceHandle<Font> font = CoreManager::GetResourceManager().Load<Font>(entry.path.ToStringView());
            const size_t index = _chain.Size();
            if (font && _chain.Add(*font, entry.baselineShift)) {
                _fonts[index] = eastl::move(font);
            } else if (i == 0) {
                return false;  // without its primary a text has no metrics: it is not drawn in a fallback alone
            } else {
                LOG_ERROR("TextFonts: cannot load the fallback font '{}'", entry.path.ToStringView());
            }
        }
        return !_chain.Empty();
    }

    TextAtlases TextFonts::GetAtlases(IRenderer& renderer, uint8_t fontMask, int pixelSize, int outlinePixels) const {
        TextAtlases atlases;
        FontAtlasLibrary& library = CoreManager::GetFontAtlasLibrary();
        for (size_t i = 0; i < _chain.Size(); ++i) {
            if ((fontMask & (1u << i)) == 0) {
                continue;
            }
            const IntrusivePtr<Font> font = _fonts[i].GetPtr();
            atlases.fill[i] = library.Get(renderer, font, pixelSize);
            if (outlinePixels > 0) {
                atlases.outline[i] = library.Get(renderer, font, pixelSize, outlinePixels);
            }
        }
        return atlases;
    }

}  // namespace BECore
