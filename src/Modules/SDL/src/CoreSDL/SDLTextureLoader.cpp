#include "SDLTextureLoader.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/IRenderer.h>
#include <CoreSDL/ImageFile.h>
#include <CoreSDL/SDLRendererBackend.h>
#include <Generated/SDLTextureLoader.gen.hpp>
#include <SDL3/SDL.h>

namespace BECore {

    bool SDLTextureLoader::CanLoad(StringView extension) const {
        if (!IsImageFileExtension(extension)) {
            return false;
        }
        // Only handle textures when the active renderer is the SDL backend.
        const auto& renderer = CoreManager::GetRenderer();
        return renderer && dynamic_cast<SDLRendererBackend*>(renderer.Get()) != nullptr;
    }

    Task<IntrusivePtr<IResource>> SDLTextureLoader::LoadAsync(PoolString path) {
        co_return LoadSync(path);
    }

    IntrusivePtr<IResource> SDLTextureLoader::LoadSync(PoolString path) {
        BE_PROFILE_SCOPE("SDLTextureLoader::Load");
        return LoadImageTexture(path, &SDLTextureLoader::Upload);
    }

    UniquePtr<IResourceLoadJob> SDLTextureLoader::MakeLoadJob(PoolString path) {
        return MakeUnique<ImageLoadJob>(path, &SDLTextureLoader::Upload);
    }

    std::expected<SDLMipTextures, String> SDLTextureLoader::UploadFile(SDLRendererBackend& backend, PoolString path) {
        const std::expected<TextureImage, String> image = ReadTextureImage(path, MakeTextureLoadOptions(path));
        if (!image) {
            return std::unexpected(image.error());
        }
        return UploadImage(backend, path, *image);
    }

    std::expected<SDLMipTextures, String> SDLTextureLoader::UploadImage(SDLRendererBackend& backend, PoolString path, const TextureImage& image) {
        const RgbaLevels& rgba = std::get<RgbaLevels>(image);  // this backend asks for no blocks
        std::expected<SDLMipTextures, String> textures = SDLMipTextures::Upload(backend, rgba.image.pixels.data(), rgba.chain);
        if (!textures) {
            return std::unexpected(Format("failed to create texture from '{}': {}", path.ToStringView(), textures.error()));
        }
        return textures;
    }

    IntrusivePtr<IResource> SDLTextureLoader::Upload(PoolString path, const std::expected<TextureImage, String>& image) {
        auto texture = New<SDLTexture>();

        auto* sdlBackend = dynamic_cast<SDLRendererBackend*>(CoreManager::GetRenderer().Get());
        if (!sdlBackend || !sdlBackend->GetSDLRenderer()) {
            LOG_ERROR("SDLTextureLoader: renderer not available when loading '{}'", path.ToStringView());
            texture->SetFailed(path);
            return texture;
        }
        if (!image) {
            LOG_ERROR("SDLTextureLoader: {}", image.error());
            texture->SetFailed(path);
            return texture;
        }

        std::expected<SDLMipTextures, String> uploaded = UploadImage(*sdlBackend, path, *image);
        if (!uploaded) {
            LOG_ERROR("SDLTextureLoader: {}", uploaded.error());
            texture->SetFailed(path);
            return texture;
        }

        float texWidth = 0.0f;
        float texHeight = 0.0f;
        SDL_GetTextureSize(uploaded->Get(0), &texWidth, &texHeight);

        texture->SetLoaded(path, std::move(*uploaded), texWidth, texHeight);
        LOG_INFO("SDLTextureLoader: loaded texture '{}' ({}x{})", path.ToStringView(), texWidth, texHeight);

        return texture;
    }

}  // namespace BECore
