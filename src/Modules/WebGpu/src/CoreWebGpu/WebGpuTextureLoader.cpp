#include "WebGpuTextureLoader.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Logger/LogEvent.h>
#include <CoreSDL/ImageFile.h>
#include <CoreWebGpu/WebGpuRendererBackend.h>
#include <CoreWebGpu/WebGpuTexture.h>
#include <Generated/WebGpuTextureLoader.gen.hpp>

namespace BECore {

    namespace {

        /// What the load of a file asks for, of the renderer that will upload it
        Optional<TextureBlockFormat> SampledBlockFormat() {
            const auto* backend = dynamic_cast<WebGpuRendererBackend*>(CoreManager::GetRenderer().Get());
            return backend ? backend->GetSampledBlockFormat() : std::nullopt;
        }

    }  // namespace

    bool WebGpuTextureLoader::CanLoad(StringView extension) const {
        if (!IsImageFileExtension(extension)) {
            return false;
        }
        const auto& renderer = CoreManager::GetRenderer();
        return renderer && dynamic_cast<WebGpuRendererBackend*>(renderer.Get()) != nullptr;
    }

    Task<IntrusivePtr<IResource>> WebGpuTextureLoader::LoadAsync(PoolString path) {
        co_return LoadSync(path);
    }

    IntrusivePtr<IResource> WebGpuTextureLoader::LoadSync(PoolString path) {
        BE_PROFILE_SCOPE("WebGpuTextureLoader::Load");
        return LoadImageTexture(path, &WebGpuTextureLoader::Upload, SampledBlockFormat());
    }

    UniquePtr<IResourceLoadJob> WebGpuTextureLoader::MakeLoadJob(PoolString path) {
        return MakeUnique<ImageLoadJob>(path, &WebGpuTextureLoader::Upload, SampledBlockFormat());
    }

    IntrusivePtr<IResource> WebGpuTextureLoader::Upload(PoolString path, const std::expected<TextureImage, String>& image) {
        auto* backend = dynamic_cast<WebGpuRendererBackend*>(CoreManager::GetRenderer().Get());
        if (!backend) {
            LOG_ERROR("WebGpuTextureLoader: renderer is not WebGpuRendererBackend when loading '{}'", path.ToStringView());
            return New<WebGpuTexture>(path);
        }
        if (!image) {
            LOG_ERROR("WebGpuTextureLoader: {}", image.error());
            return New<WebGpuTexture>(path);
        }

        IntrusivePtr<ITexture> texture;
        if (const BlockImage* blocks = std::get_if<BlockImage>(&*image)) {
            texture = backend->CreateFileTexture(path, *blocks);
        } else {
            const RgbaLevels& rgba = std::get<RgbaLevels>(*image);
            texture = backend->CreateFileTexture(path, rgba.image.pixels.data(), rgba.chain);
        }
        if (!texture) {
            LOG_ERROR("WebGpuTextureLoader: no texture for '{}'", path.ToStringView());
            return New<WebGpuTexture>(path);
        }
        return texture;
    }

}  // namespace BECore
