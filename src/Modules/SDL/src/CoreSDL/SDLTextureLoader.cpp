#include "SDLTextureLoader.h"

#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Resource/TextureLibrary.h>
#include <CoreSDL/ImageFile.h>
#include <CoreSDL/SDLRendererBackend.h>
#include <Generated/SDLTextureLoader.gen.hpp>
#include <SDL3/SDL.h>

namespace BECore {

    bool SDLTextureLoader::CanLoad(StringView extension) const {
        if (extension != ".bmp" && extension != ".png" && extension != ".jpg" && extension != ".jpeg") {
            return false;
        }
        // Only handle textures when the active renderer is the SDL backend.
        const auto& renderer = CoreManager::GetRenderer();
        return renderer && dynamic_cast<SDLRendererBackend*>(renderer.Get()) != nullptr;
    }

    Task<IntrusivePtr<IResource>> SDLTextureLoader::LoadAsync(PoolString path) {
        co_return LoadInternal(path);
    }

    IntrusivePtr<IResource> SDLTextureLoader::LoadSync(PoolString path) {
        return LoadInternal(path);
    }

    std::expected<SDLMipTextures, String> SDLTextureLoader::UploadFile(SDLRendererBackend& backend, PoolString path) {
        const auto realPath = CoreManager::GetFileSystem().ResolvePath(path.ToStringView());
        auto image = ReadImageFile(realPath);
        if (!image) {
            return std::unexpected(Format("failed to load image '{}': {}", path.ToStringView(), image.error()));
        }

        std::expected<SDLMipTextures, String> textures = SDLMipTextures::Upload(backend, image->pixels.data(), image->width, image->height, CoreManager::GetTextureLibrary().MipsFor(path));
        if (!textures) {
            return std::unexpected(Format("failed to create texture from '{}': {}", path.ToStringView(), textures.error()));
        }
        return textures;
    }

    IntrusivePtr<SDLTexture> SDLTextureLoader::LoadInternal(PoolString path) {
        BE_PROFILE_SCOPE("SDLTextureLoader::Load");
        auto texture = New<SDLTexture>();

        auto* sdlBackend = dynamic_cast<SDLRendererBackend*>(CoreManager::GetRenderer().Get());
        if (!sdlBackend || !sdlBackend->GetSDLRenderer()) {
            LOG_ERROR("SDLTextureLoader: renderer not available when loading '{}'", path.ToStringView());
            texture->SetFailed(path);
            return texture;
        }

        std::expected<SDLMipTextures, String> uploaded = UploadFile(*sdlBackend, path);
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
