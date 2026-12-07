#include "SdlGpuTextureLoader.h"

#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Resource/TextureLibrary.h>
#include <CoreSDL/ImageFile.h>
#include <CoreSdlGpu/SdlGpuRendererBackend.h>
#include <CoreSdlGpu/SdlGpuTexture.h>
#include <Generated/SdlGpuTextureLoader.gen.hpp>

namespace BECore {

    bool SdlGpuTextureLoader::CanLoad(StringView extension) const {
        if (extension != ".bmp" && extension != ".png" && extension != ".jpg" && extension != ".jpeg") {
            return false;
        }
        const auto& renderer = CoreManager::GetRenderer();
        return renderer && dynamic_cast<SdlGpuRendererBackend*>(renderer.Get()) != nullptr;
    }

    Task<IntrusivePtr<IResource>> SdlGpuTextureLoader::LoadAsync(PoolString path) {
        co_return LoadInternal(path);
    }

    IntrusivePtr<IResource> SdlGpuTextureLoader::LoadSync(PoolString path) {
        return LoadInternal(path);
    }

    IntrusivePtr<IResource> SdlGpuTextureLoader::LoadInternal(PoolString path) {
        BE_PROFILE_SCOPE("SdlGpuTextureLoader::Load");
        auto* backend = dynamic_cast<SdlGpuRendererBackend*>(CoreManager::GetRenderer().Get());
        if (!backend) {
            LOG_ERROR("SdlGpuTextureLoader: renderer is not SdlGpuRendererBackend when loading '{}'", path.ToStringView());
            return New<SdlGpuTexture>(path);
        }

        const auto realPath = CoreManager::GetFileSystem().ResolvePath(path.ToStringView());
        const auto image = ReadImageFile(realPath);
        if (!image) {
            LOG_ERROR("SdlGpuTextureLoader: failed to load image '{}': {}", path.ToStringView(), image.error());
            return New<SdlGpuTexture>(path);
        }

        IntrusivePtr<ITexture> texture = backend->CreateFileTexture(path, image->pixels.data(), image->width, image->height, CoreManager::GetTextureLibrary().MipsFor(path));
        if (!texture) {
            LOG_ERROR("SdlGpuTextureLoader: no texture for '{}'", path.ToStringView());
            return New<SdlGpuTexture>(path);
        }
        return texture;
    }

}  // namespace BECore
