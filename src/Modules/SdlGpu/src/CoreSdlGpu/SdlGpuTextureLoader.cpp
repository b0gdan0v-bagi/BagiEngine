#include "SdlGpuTextureLoader.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Logger/LogEvent.h>
#include <CoreSDL/ImageFile.h>
#include <CoreSdlGpu/SdlGpuRendererBackend.h>
#include <CoreSdlGpu/SdlGpuTexture.h>
#include <Generated/SdlGpuTextureLoader.gen.hpp>

namespace BECore {

    bool SdlGpuTextureLoader::CanLoad(StringView extension) const {
        if (!IsImageFileExtension(extension)) {
            return false;
        }
        const auto& renderer = CoreManager::GetRenderer();
        return renderer && dynamic_cast<SdlGpuRendererBackend*>(renderer.Get()) != nullptr;
    }

    Task<IntrusivePtr<IResource>> SdlGpuTextureLoader::LoadAsync(PoolString path) {
        co_return LoadSync(path);
    }

    IntrusivePtr<IResource> SdlGpuTextureLoader::LoadSync(PoolString path) {
        BE_PROFILE_SCOPE("SdlGpuTextureLoader::Load");
        return LoadImageTexture(path, &SdlGpuTextureLoader::Upload);
    }

    UniquePtr<IResourceLoadJob> SdlGpuTextureLoader::MakeLoadJob(PoolString path) {
        return MakeUnique<ImageLoadJob>(path, &SdlGpuTextureLoader::Upload);
    }

    IntrusivePtr<IResource> SdlGpuTextureLoader::Upload(PoolString path, const std::expected<TextureImage, String>& image) {
        auto* backend = dynamic_cast<SdlGpuRendererBackend*>(CoreManager::GetRenderer().Get());
        if (!backend) {
            LOG_ERROR("SdlGpuTextureLoader: renderer is not SdlGpuRendererBackend when loading '{}'", path.ToStringView());
            return New<SdlGpuTexture>(path);
        }
        if (!image) {
            LOG_ERROR("SdlGpuTextureLoader: {}", image.error());
            return New<SdlGpuTexture>(path);
        }

        const RgbaLevels& rgba = std::get<RgbaLevels>(*image);
        IntrusivePtr<ITexture> texture = backend->CreateFileTexture(path, rgba.image.pixels.data(), rgba.chain);
        if (!texture) {
            LOG_ERROR("SdlGpuTextureLoader: no texture for '{}'", path.ToStringView());
            return New<SdlGpuTexture>(path);
        }
        return texture;
    }

}  // namespace BECore
