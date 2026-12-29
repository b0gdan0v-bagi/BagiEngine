#include "WebGlTextureLoader.h"

#include <CoreSDL/TextureLoading.h>
#include <CoreWebGl/WebGlRendererBackend.h>
#include <CoreWebGl/WebGlTexture.h>
#include <Generated/WebGlTextureLoader.gen.hpp>

namespace BECore {

    bool WebGlTextureLoader::CanLoad(StringView extension) const {
        return CanLoadImageFor<WebGlRendererBackend>(extension);
    }

    Task<IntrusivePtr<IResource>> WebGlTextureLoader::LoadAsync(PoolString path) {
        co_return LoadSync(path);
    }

    IntrusivePtr<IResource> WebGlTextureLoader::LoadSync(PoolString path) {
        BE_PROFILE_SCOPE("WebGlTextureLoader::Load");
        return LoadImageTexture(path, &WebGlTextureLoader::Upload, SampledBlockFormat<WebGlRendererBackend>());
    }

    UniquePtr<IResourceLoadJob> WebGlTextureLoader::MakeLoadJob(PoolString path) {
        return MakeUnique<ImageLoadJob>(path, &WebGlTextureLoader::Upload, SampledBlockFormat<WebGlRendererBackend>());
    }

    IntrusivePtr<IResource> WebGlTextureLoader::Upload(PoolString path, const std::expected<TextureImage, String>& image) {
        return UploadFileTexture<WebGlRendererBackend, WebGlTexture>(GetStaticTypeName(), path, image);
    }

}  // namespace BECore
