#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/MipChain.h>
#include <BECore/Renderer/TextureMips.h>
#include <BECore/Resource/IResource.h>
#include <BECore/Resource/IResourceLoadJob.h>
#include <BECore/Types/Types.h>
#include <CoreSDL/ImageFile.h>
#include <cstddef>
#include <expected>

namespace BECore {

    /// An image file read for a texture: level 0 as the file holds it, and the levels below it
    struct TextureImage {
        RgbaImage image;
        MipChain chain;
    };

    /// Resolves @p path, reads the file and builds the levels @p mips allows. Any thread. The error is a line for a log that names the file
    [[nodiscard]] std::expected<TextureImage, String> ReadTextureImage(PoolString path, TextureMips mips);

    /// The last step of a texture loader, on the main thread: the texture of the active backend from @p image. Never null: a Failed texture,
    /// already logged, when the file was not read or the backend makes none
    using TextureUpload = IntrusivePtr<IResource> (*)(PoolString path, const std::expected<TextureImage, String>& image);

    /// The load of a texture from an image file, for the loader of every backend: Decode() reads and filters, Finish() only uploads
    class ImageLoadJob final : public IResourceLoadJob {
    public:
        /// Main thread: asks TextureLibrary for the levels of @p path
        ImageLoadJob(PoolString path, TextureUpload upload);

        void Decode() override;
        [[nodiscard]] size_t UploadBytes() const override;
        [[nodiscard]] IntrusivePtr<IResource> Finish() override;

    private:
        PoolString _path;
        TextureMips _mips;
        TextureUpload _upload;
        std::expected<TextureImage, String> _image;
    };

    /// The blocking load of a texture loader: the same job, run through on the calling (main) thread
    [[nodiscard]] IntrusivePtr<IResource> LoadImageTexture(PoolString path, TextureUpload upload);

}  // namespace BECore
