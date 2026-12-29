#include "SdlGpuTextureLoader.h"

#include <CoreSDL/TextureLoading.h>
#include <CoreSdlGpu/SdlGpuRendererBackend.h>
#include <CoreSdlGpu/SdlGpuTexture.h>
#include <Generated/SdlGpuTextureLoader.gen.hpp>

namespace BECore {

    bool SdlGpuTextureLoader::CanLoad(StringView extension) const {
        return CanLoadImageFor<SdlGpuRendererBackend>(extension);
    }

    Task<IntrusivePtr<IResource>> SdlGpuTextureLoader::LoadAsync(PoolString path) {
        co_return LoadSync(path);
    }

    IntrusivePtr<IResource> SdlGpuTextureLoader::LoadSync(PoolString path) {
        BE_PROFILE_SCOPE("SdlGpuTextureLoader::Load");
        return LoadImageTexture(path, &SdlGpuTextureLoader::Upload, SampledBlockFormat<SdlGpuRendererBackend>());
    }

    UniquePtr<IResourceLoadJob> SdlGpuTextureLoader::MakeLoadJob(PoolString path) {
        return MakeUnique<ImageLoadJob>(path, &SdlGpuTextureLoader::Upload, SampledBlockFormat<SdlGpuRendererBackend>());
    }

    IntrusivePtr<IResource> SdlGpuTextureLoader::Upload(PoolString path, const std::expected<TextureImage, String>& image) {
        return UploadFileTexture<SdlGpuRendererBackend, SdlGpuTexture>(GetStaticTypeName(), path, image);
    }

}  // namespace BECore
