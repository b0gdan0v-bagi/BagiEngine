#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/BlockImage.h>
#include <BECore/Renderer/MipChain.h>
#include <BECore/Renderer/TextureMips.h>
#include <BECore/Resource/IResource.h>
#include <BECore/Resource/IResourceLoadJob.h>
#include <BECore/Types/Types.h>
#include <CoreSDL/ImageFile.h>
#include <cstddef>
#include <expected>

namespace BECore {

    /// Level 0 of a picture as RGBA8, and the levels below it
    struct RgbaLevels {
        RgbaImage image;
        MipChain chain;
    };

    /// What a texture is made of: RGBA8 levels, or the blocks of the cooked file in the format the load asked for
    using TextureImage = Variant<RgbaLevels, BlockImage>;

    /// What a load takes of a picture, asked on the main thread before any file is read
    struct TextureLoadOptions {
        TextureMips mips;
        bool useCooked = true;                       ///< false: the picture is read even when a cooked file lies beside it
        Optional<TextureBlockFormat> blockFormat;    ///< what the backend samples; none: a cooked file is read as RGBA8
        TexelContent content = TexelContent::Color;  ///< Data: the levels are averaged as numbers and no cooked file is read
    };

    /**
     * @brief Main thread: what TextureLibrary says about the file of @p path, for a backend that samples @p blockFormat
     *
     * The key of a data texture (BECore/Resource/DataTexturePath.h) asks for data, read from the picture: a cooked file holds levels
     * averaged as colour, in blocks the backends sample as sRGB.
     */
    [[nodiscard]] TextureLoadOptions MakeTextureLoadOptions(PoolString path, Optional<TextureBlockFormat> blockFormat = std::nullopt);

    /**
     * @brief Resolves the file of @p path and reads the texture: from the cooked file beside the picture (CoreSDL/CookedTexture.h) while its source key
     * is that of the picture's bytes, else from the picture, the levels of which are built here
     *
     * A cooked file that is stale or does not read is a warning in the log, and the picture is read. Any thread. The error is a line for a
     * log that names the file.
     */
    [[nodiscard]] std::expected<TextureImage, String> ReadTextureImage(PoolString path, const TextureLoadOptions& options);

    /// The last step of a texture loader, on the main thread: the texture of the active backend from @p image. Never null: a Failed texture,
    /// already logged, when the file was not read or the backend makes none
    using TextureUpload = IntrusivePtr<IResource> (*)(PoolString path, const std::expected<TextureImage, String>& image);

    /// The load of a texture from an image file, for the loader of every backend: Decode() reads and filters, Finish() only uploads
    class ImageLoadJob final : public IResourceLoadJob {
    public:
        /// Main thread: MakeTextureLoadOptions() of @p path
        ImageLoadJob(PoolString path, TextureUpload upload, Optional<TextureBlockFormat> blockFormat = std::nullopt);

        void Decode() override;
        [[nodiscard]] size_t UploadBytes() const override;
        [[nodiscard]] IntrusivePtr<IResource> Finish() override;

    private:
        PoolString _path;
        TextureLoadOptions _options;
        TextureUpload _upload;
        std::expected<TextureImage, String> _image;
    };

    /// The blocking load of a texture loader: the same job, run through on the calling (main) thread
    [[nodiscard]] IntrusivePtr<IResource> LoadImageTexture(PoolString path, TextureUpload upload, Optional<TextureBlockFormat> blockFormat = std::nullopt);

}  // namespace BECore
