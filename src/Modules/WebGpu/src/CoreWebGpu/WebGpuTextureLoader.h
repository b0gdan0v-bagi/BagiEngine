#pragma once

#include <BECore/Resource/IResourceLoader.h>
#include <CoreSDL/ImageLoadJob.h>

namespace BECore {

    /// Loads image files into textures of WebGpuRendererBackend. CanLoad() is true only while it is the active renderer, so the loader of
    /// another renderer serves its own
    class WebGpuTextureLoader : public IResourceLoader {
        BE_CLASS(WebGpuTextureLoader)
    public:
        WebGpuTextureLoader() = default;
        ~WebGpuTextureLoader() override = default;

        bool CanLoad(StringView extension) const override;
        [[nodiscard]] bool MakesTextures() const override {
            return true;
        }
        Task<IntrusivePtr<IResource>> LoadAsync(PoolString path) override;
        IntrusivePtr<IResource> LoadSync(PoolString path) override;
        UniquePtr<IResourceLoadJob> MakeLoadJob(PoolString path) override;

    private:
        static IntrusivePtr<IResource> Upload(PoolString path, const std::expected<TextureImage, String>& image);
    };

}  // namespace BECore
