#pragma once

#include <BECore/Resource/IResourceLoader.h>
#include <CoreSDL/ImageLoadJob.h>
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
        [[nodiscard]] bool MakesTextures() const override {
            return true;
        }
        Task<IntrusivePtr<IResource>> LoadAsync(PoolString path) override;
        IntrusivePtr<IResource> LoadSync(PoolString path) override;
        UniquePtr<IResourceLoadJob> MakeLoadJob(PoolString path) override;

        /// Reads the image file at @p path and makes the textures of @p backend from it, with the mip levels
        /// `TextureLibrary::MipsFor` gives the path (counted as uploads); the error says what failed. For a texture made again after a
        /// device reset (`SDLRendererBackend`)
        [[nodiscard]] static std::expected<SDLMipTextures, String> UploadFile(SDLRendererBackend& backend, PoolString path);

    private:
        static IntrusivePtr<IResource> Upload(PoolString path, const std::expected<TextureImage, String>& image);
        static std::expected<SDLMipTextures, String> UploadImage(SDLRendererBackend& backend, PoolString path, const TextureImage& image);
    };

}  // namespace BECore
