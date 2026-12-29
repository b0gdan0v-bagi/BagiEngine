#pragma once

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Logger/Logger.h>
#include <BECore/Renderer/IRenderer.h>
#include <CoreSDL/ImageFile.h>
#include <CoreSDL/ImageLoadJob.h>
#include <expected>

// What the texture loaders of the renderer backends share. Each loader is a class of its own, for its registration in the factory, and
// its backend is the parameter here

namespace BECore {

    /// The renderer in use when it is a TBackend, else null
    template <typename TBackend>
    [[nodiscard]] TBackend* ActiveBackend() {
        return dynamic_cast<TBackend*>(CoreManager::GetRenderer().Get());
    }

    /// CanLoad() of the loader of TBackend: the loaders of the backends share their extensions, so the active renderer picks the one
    template <typename TBackend>
    [[nodiscard]] bool CanLoadImageFor(StringView extension) {
        return IsImageFileExtension(extension) && ActiveBackend<TBackend>() != nullptr;
    }

    /// What the load of a file asks for, of the renderer that will upload it
    template <typename TBackend>
    [[nodiscard]] Optional<TextureBlockFormat> SampledBlockFormat() {
        const TBackend* backend = ActiveBackend<TBackend>();
        return backend ? backend->GetSampledBlockFormat() : std::nullopt;
    }

    /**
     * @brief The body of a TextureUpload: @p upload(backend, image) with the active TBackend
     *
     * @p makeFailed() is the answer, logged under @p loader, when TBackend is not the active renderer or the file was not read. A failure
     * of @p upload is @p upload's to answer.
     */
    template <typename TBackend, typename TMakeFailed, typename TUpload>
    [[nodiscard]] IntrusivePtr<IResource> UploadToActiveBackend(StringView loader, PoolString path, const std::expected<TextureImage, String>& image, TMakeFailed&& makeFailed, TUpload&& upload) {
        TBackend* backend = ActiveBackend<TBackend>();
        if (!backend) {
            LOG_ERROR("{}: its renderer is not the active one when loading '{}'", loader, path.ToStringView());
            return makeFailed();
        }
        if (!image) {
            LOG_ERROR("{}: {}", loader, image.error());
            return makeFailed();
        }
        return upload(*backend, *image);
    }

    /// The TextureUpload of a backend with CreateFileTexture(), whose TTexture made of a path alone is a failed one
    template <typename TBackend, typename TTexture>
    [[nodiscard]] IntrusivePtr<IResource> UploadFileTexture(StringView loader, PoolString path, const std::expected<TextureImage, String>& image) {
        const auto failed = [path]() -> IntrusivePtr<IResource> { return New<TTexture>(path); };
        return UploadToActiveBackend<TBackend>(loader, path, image, failed, [&](TBackend& backend, const TextureImage& read) -> IntrusivePtr<IResource> {
            IntrusivePtr<ITexture> texture;
            if (const BlockImage* blocks = std::get_if<BlockImage>(&read)) {
                texture = backend.CreateFileTexture(path, *blocks);
            } else {
                const RgbaLevels& rgba = std::get<RgbaLevels>(read);
                texture = backend.CreateFileTexture(path, rgba.image.pixels.data(), rgba.chain);
            }
            if (!texture) {
                LOG_ERROR("{}: no texture for '{}'", loader, path.ToStringView());
                return failed();
            }
            return texture;
        });
    }

}  // namespace BECore
