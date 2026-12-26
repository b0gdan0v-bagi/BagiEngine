#pragma once

#include <BECore/Resource/IResourceLoader.h>
#include <CoreSDL/ImageLoadJob.h>

namespace BECore {

    /// Loads image files into textures of SdlGpuRendererBackend. CanLoad() is true only while it is the active renderer, so the loaders of
    /// the other backends serve theirs
    class SdlGpuTextureLoader : public IResourceLoader {
        BE_CLASS(SdlGpuTextureLoader)
    public:
        SdlGpuTextureLoader() = default;
        ~SdlGpuTextureLoader() override = default;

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
