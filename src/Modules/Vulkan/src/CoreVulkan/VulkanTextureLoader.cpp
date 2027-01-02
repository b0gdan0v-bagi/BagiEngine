#include "VulkanTextureLoader.h"

#include <CoreSDL/TextureLoading.h>
#include <CoreVulkan/VulkanRendererBackend.h>
#include <CoreVulkan/VulkanTexture.h>
#include <CoreVulkan/VulkanTextureUpload.h>
#include <Generated/VulkanTextureLoader.gen.hpp>

namespace BECore {

    bool VulkanTextureLoader::CanLoad(StringView extension) const {
        return CanLoadImageFor<VulkanRendererBackend>(extension);
    }

    Task<IntrusivePtr<IResource>> VulkanTextureLoader::LoadAsync(PoolString path) {
        co_return LoadSync(path);
    }

    IntrusivePtr<IResource> VulkanTextureLoader::LoadSync(PoolString path) {
        BE_PROFILE_SCOPE("VulkanTextureLoader::Load");
        return LoadImageTexture(path, &VulkanTextureLoader::Upload, SampledBlockFormat<VulkanRendererBackend>());
    }

    UniquePtr<IResourceLoadJob> VulkanTextureLoader::MakeLoadJob(PoolString path) {
        return MakeUnique<ImageLoadJob>(path, &VulkanTextureLoader::Upload, SampledBlockFormat<VulkanRendererBackend>());
    }

    IntrusivePtr<IResource> VulkanTextureLoader::Upload(PoolString path, const std::expected<TextureImage, String>& image) {
        const auto failed = [path]() -> IntrusivePtr<IResource> {
            auto texture = New<VulkanTexture>();
            texture->SetFailed(path);
            return texture;
        };
        return UploadToActiveBackend<VulkanRendererBackend>(GetStaticTypeName(), path, image, failed, [path](VulkanRendererBackend& backend, const TextureImage& read) -> IntrusivePtr<IResource> {
            if (const BlockImage* blocks = std::get_if<BlockImage>(&read)) {
                return VulkanTextureUpload::Upload(backend, path, *blocks);
            }
            // The bytes are R,G,B,A in memory, which is what both RGBA8 formats of VulkanTextureUpload read
            const RgbaLevels& rgba = std::get<RgbaLevels>(read);
            return VulkanTextureUpload::Upload(backend, path, rgba.image.pixels.data(), rgba.chain, rgba.chain.GetContent());
        });
    }

}  // namespace BECore
