#include "WebGlTextureLoader.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Logger/LogEvent.h>
#include <CoreSDL/ImageFile.h>
#include <CoreWebGl/WebGlRendererBackend.h>
#include <CoreWebGl/WebGlTexture.h>
#include <Generated/WebGlTextureLoader.gen.hpp>

namespace BECore {

    namespace {

        /// What the load of a file asks for, of the renderer that will upload it
        Optional<TextureBlockFormat> SampledBlockFormat() {
            const auto* backend = dynamic_cast<WebGlRendererBackend*>(CoreManager::GetRenderer().Get());
            return backend ? backend->GetSampledBlockFormat() : std::nullopt;
        }

    }  // namespace

    bool WebGlTextureLoader::CanLoad(StringView extension) const {
        if (!IsImageFileExtension(extension)) {
            return false;
        }
        const auto& renderer = CoreManager::GetRenderer();
        return renderer && dynamic_cast<WebGlRendererBackend*>(renderer.Get()) != nullptr;
    }

    Task<IntrusivePtr<IResource>> WebGlTextureLoader::LoadAsync(PoolString path) {
        co_return LoadSync(path);
    }

    IntrusivePtr<IResource> WebGlTextureLoader::LoadSync(PoolString path) {
        BE_PROFILE_SCOPE("WebGlTextureLoader::Load");
        return LoadImageTexture(path, &WebGlTextureLoader::Upload, SampledBlockFormat());
    }

    UniquePtr<IResourceLoadJob> WebGlTextureLoader::MakeLoadJob(PoolString path) {
        return MakeUnique<ImageLoadJob>(path, &WebGlTextureLoader::Upload, SampledBlockFormat());
    }

    IntrusivePtr<IResource> WebGlTextureLoader::Upload(PoolString path, const std::expected<TextureImage, String>& image) {
        auto* backend = dynamic_cast<WebGlRendererBackend*>(CoreManager::GetRenderer().Get());
        if (!backend) {
            LOG_ERROR("WebGlTextureLoader: renderer is not WebGlRendererBackend when loading '{}'", path.ToStringView());
            return New<WebGlTexture>(path);
        }
        if (!image) {
            LOG_ERROR("WebGlTextureLoader: {}", image.error());
            return New<WebGlTexture>(path);
        }

        IntrusivePtr<ITexture> texture;
        if (const BlockImage* blocks = std::get_if<BlockImage>(&*image)) {
            texture = backend->CreateFileTexture(path, *blocks);
        } else {
            const RgbaLevels& rgba = std::get<RgbaLevels>(*image);
            texture = backend->CreateFileTexture(path, rgba.image.pixels.data(), rgba.chain);
        }
        if (!texture) {
            LOG_ERROR("WebGlTextureLoader: no texture for '{}'", path.ToStringView());
            return New<WebGlTexture>(path);
        }
        return texture;
    }

}  // namespace BECore
