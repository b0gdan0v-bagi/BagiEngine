#pragma once

#include <BECore/Resource/IResourceLoader.h>
#include <CoreSDL/ImageLoadJob.h>

namespace BECore {

    /**
     * Resource loader that creates VulkanTexture objects from image files.
     *
     * CanLoad() returns true only when the active renderer is VulkanRendererBackend,
     * so this loader yields to SDLTextureLoader when running the SDL backend.
     */
    class VulkanTextureLoader : public IResourceLoader {
        BE_CLASS(VulkanTextureLoader)
    public:
        VulkanTextureLoader() = default;
        ~VulkanTextureLoader() override = default;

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
