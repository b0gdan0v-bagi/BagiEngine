#include "WebGpuTextureLoader.h"

#include <CoreSDL/TextureLoading.h>
#include <CoreWebGpu/WebGpuRendererBackend.h>
#include <CoreWebGpu/WebGpuTexture.h>
#include <Generated/WebGpuTextureLoader.gen.hpp>

namespace BECore {

    bool WebGpuTextureLoader::CanLoad(StringView extension) const {
        return CanLoadImageFor<WebGpuRendererBackend>(extension);
    }

    Task<IntrusivePtr<IResource>> WebGpuTextureLoader::LoadAsync(PoolString path) {
        co_return LoadSync(path);
    }

    IntrusivePtr<IResource> WebGpuTextureLoader::LoadSync(PoolString path) {
        BE_PROFILE_SCOPE("WebGpuTextureLoader::Load");
        return LoadImageTexture(path, &WebGpuTextureLoader::Upload, SampledBlockFormat<WebGpuRendererBackend>());
    }

    UniquePtr<IResourceLoadJob> WebGpuTextureLoader::MakeLoadJob(PoolString path) {
        return MakeUnique<ImageLoadJob>(path, &WebGpuTextureLoader::Upload, SampledBlockFormat<WebGpuRendererBackend>());
    }

    IntrusivePtr<IResource> WebGpuTextureLoader::Upload(PoolString path, const std::expected<TextureImage, String>& image) {
        return UploadFileTexture<WebGpuRendererBackend, WebGpuTexture>(GetStaticTypeName(), path, image);
    }

}  // namespace BECore
