#include "WebGlTextureLoader.h"

#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Resource/TextureLibrary.h>
#include <CoreSDL/ImageFile.h>
#include <CoreWebGl/WebGlRendererBackend.h>
#include <CoreWebGl/WebGlTexture.h>
#include <Generated/WebGlTextureLoader.gen.hpp>

namespace BECore {

    bool WebGlTextureLoader::CanLoad(StringView extension) const {
        if (extension != ".bmp" && extension != ".png" && extension != ".jpg" && extension != ".jpeg") {
            return false;
        }
        const auto& renderer = CoreManager::GetRenderer();
        return renderer && dynamic_cast<WebGlRendererBackend*>(renderer.Get()) != nullptr;
    }

    Task<IntrusivePtr<IResource>> WebGlTextureLoader::LoadAsync(PoolString path) {
        co_return LoadInternal(path);
    }

    IntrusivePtr<IResource> WebGlTextureLoader::LoadSync(PoolString path) {
        return LoadInternal(path);
    }

    IntrusivePtr<IResource> WebGlTextureLoader::LoadInternal(PoolString path) {
        BE_PROFILE_SCOPE("WebGlTextureLoader::Load");
        auto* backend = dynamic_cast<WebGlRendererBackend*>(CoreManager::GetRenderer().Get());
        if (!backend) {
            LOG_ERROR("WebGlTextureLoader: renderer is not WebGlRendererBackend when loading '{}'", path.ToStringView());
            return New<WebGlTexture>(path);
        }

        const auto realPath = CoreManager::GetFileSystem().ResolvePath(path.ToStringView());
        const auto image = ReadImageFile(realPath);
        if (!image) {
            LOG_ERROR("WebGlTextureLoader: failed to load image '{}': {}", path.ToStringView(), image.error());
            return New<WebGlTexture>(path);
        }

        IntrusivePtr<ITexture> texture = backend->CreateFileTexture(path, image->pixels.data(), image->width, image->height, CoreManager::GetTextureLibrary().MipsFor(path));
        if (!texture) {
            LOG_ERROR("WebGlTextureLoader: no texture for '{}'", path.ToStringView());
            return New<WebGlTexture>(path);
        }
        return texture;
    }

}  // namespace BECore
