#include "VulkanTextureLoader.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/IRenderer.h>
#include <CoreSDL/ImageFile.h>
#include <CoreVulkan/VulkanRendererBackend.h>
#include <CoreVulkan/VulkanTexture.h>
#include <CoreVulkan/VulkanTextureUpload.h>
#include <Generated/VulkanTextureLoader.gen.hpp>

namespace BECore {

    namespace {

        /// What the load of a file asks for, of the renderer that will upload it
        Optional<TextureBlockFormat> SampledBlockFormat() {
            const auto* backend = dynamic_cast<VulkanRendererBackend*>(CoreManager::GetRenderer().Get());
            return backend ? backend->GetSampledBlockFormat() : std::nullopt;
        }

    }  // namespace

    bool VulkanTextureLoader::CanLoad(StringView extension) const {
        if (!IsImageFileExtension(extension)) {
            return false;
        }
        const auto& renderer = CoreManager::GetRenderer();
        return renderer && dynamic_cast<VulkanRendererBackend*>(renderer.Get()) != nullptr;
    }

    Task<IntrusivePtr<IResource>> VulkanTextureLoader::LoadAsync(PoolString path) {
        co_return LoadSync(path);
    }

    IntrusivePtr<IResource> VulkanTextureLoader::LoadSync(PoolString path) {
        BE_PROFILE_SCOPE("VulkanTextureLoader::Load");
        return LoadImageTexture(path, &VulkanTextureLoader::Upload, SampledBlockFormat());
    }

    UniquePtr<IResourceLoadJob> VulkanTextureLoader::MakeLoadJob(PoolString path) {
        return MakeUnique<ImageLoadJob>(path, &VulkanTextureLoader::Upload, SampledBlockFormat());
    }

    IntrusivePtr<IResource> VulkanTextureLoader::Upload(PoolString path, const std::expected<TextureImage, String>& image) {
        const auto failed = [path] {
            auto texture = New<VulkanTexture>();
            texture->SetFailed(path);
            return texture;
        };
        auto* backend = dynamic_cast<VulkanRendererBackend*>(CoreManager::GetRenderer().Get());
        if (!backend) {
            LOG_ERROR("VulkanTextureLoader: renderer is not VulkanRendererBackend when loading '{}'", path.ToStringView());
            return failed();
        }
        if (!image) {
            LOG_ERROR("VulkanTextureLoader: {}", image.error());
            return failed();
        }

        if (const BlockImage* blocks = std::get_if<BlockImage>(&*image)) {
            return VulkanTextureUpload::Upload(*backend, path, *blocks);
        }
        // The bytes are R,G,B,A in memory, which is what VK_FORMAT_R8G8B8A8_SRGB reads
        const RgbaLevels& rgba = std::get<RgbaLevels>(*image);
        return VulkanTextureUpload::Upload(*backend, path, rgba.image.pixels.data(), rgba.chain, TexelContent::Color);
    }

}  // namespace BECore
