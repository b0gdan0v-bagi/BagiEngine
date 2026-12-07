#pragma once

#include <BECore/Resource/IResourceLoader.h>

namespace BECore {

    /// Loads image files into textures of SdlGpuRendererBackend. CanLoad() is true only while it is the active renderer, so the loaders of
    /// the other backends serve theirs
    class SdlGpuTextureLoader : public IResourceLoader {
        BE_CLASS(SdlGpuTextureLoader)
    public:
        SdlGpuTextureLoader() = default;
        ~SdlGpuTextureLoader() override = default;

        bool CanLoad(StringView extension) const override;
        Task<IntrusivePtr<IResource>> LoadAsync(PoolString path) override;
        IntrusivePtr<IResource> LoadSync(PoolString path) override;

    private:
        // Never empty: a file that cannot be made a texture gives a failed one
        IntrusivePtr<IResource> LoadInternal(PoolString path);
    };

}  // namespace BECore
