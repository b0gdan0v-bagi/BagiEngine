#pragma once

#include <BECore/Resource/BackgroundResourceLoader.h>

namespace BECore {

    /**
     * @brief Loads .ttf and .otf files into Font resources.
     *
     * Reads the bytes and parses the font on the CPU only, so it may run on a pool thread (`LoadAsync`). Glyph textures
     * are made later, lazily, on the main thread (FontAtlas).
     */
    class FontLoader : public BackgroundResourceLoader {
        BE_CLASS(FontLoader)
    public:
        FontLoader();
        ~FontLoader() override = default;

        bool CanLoad(StringView extension) const override;

    private:
        IntrusivePtr<IResource> Load(PoolString path) override;
    };

}  // namespace BECore
