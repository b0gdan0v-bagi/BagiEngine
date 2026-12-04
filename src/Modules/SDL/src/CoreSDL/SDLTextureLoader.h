#pragma once

#include <BECore/Resource/IResourceLoader.h>
#include <CoreSDL/SDLTexture.h>
#include <expected>

namespace BECore {

    class SDLRendererBackend;

    class SDLTextureLoader : public IResourceLoader {
        BE_CLASS(SDLTextureLoader)
    public:
        SDLTextureLoader() = default;
        ~SDLTextureLoader() override = default;

        bool CanLoad(StringView extension) const override;
        Task<IntrusivePtr<IResource>> LoadAsync(PoolString path) override;
        IntrusivePtr<IResource> LoadSync(PoolString path) override;

        /// Reads the image file at @p path and makes the textures of @p backend from it, with the mip levels
        /// `TextureLibrary::MipsFor` gives the path (counted as uploads); the error says what failed. The loader's own step, also used to
        /// make a texture again after a device reset (`SDLRendererBackend`)
        [[nodiscard]] static std::expected<SDLMipTextures, String> UploadFile(SDLRendererBackend& backend, PoolString path);

    private:
        IntrusivePtr<SDLTexture> LoadInternal(PoolString path);
    };

}  // namespace BECore
