#include "ImageLoadJob.h"

#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Resource/DataTexturePath.h>
#include <BECore/Resource/TextureLibrary.h>
#include <CoreSDL/CookedTexture.h>

namespace BECore {

    namespace {

        /// What the cooked file of the picture at @p picture gives under @p options. Nothing: there is no such file, or it cannot stand for the
        /// picture, and then the picture is read
        Optional<TextureImage> ReadCookedImage(const Path& picture, const TextureLoadOptions& options) {
            const String cookedPath = CookedTexturePath(picture.View());
            if (!GetFileInfo(cookedPath)) {
                return std::nullopt;
            }
            // Without its picture a cooked file is left over, and reading the picture says what is missing
            const auto source = ReadFileBytes(picture.View());
            if (!source) {
                return std::nullopt;
            }
            const auto unused = [&cookedPath](StringView reason) -> Optional<TextureImage> {
                LOG_WARNING("cooked texture '{}' is not used: {}", cookedPath, reason);
                return std::nullopt;
            };
            auto bytes = ReadFileBytes(cookedPath);
            if (!bytes) {
                return unused(bytes.error());
            }
            const auto cooked = CookedTexture::Open(std::move(*bytes));
            if (!cooked) {
                return unused(cooked.error());
            }
            if (cooked->GetSourceKey() != StringView{CookedSourceKey({source->data(), source->size()}, options.mips)}) {
                return unused("it was not cooked from this picture with these settings");
            }

            if (options.blockFormat) {
                auto blocks = cooked->ReadBlocks(*options.blockFormat, options.mips);
                if (!blocks) {
                    return unused(blocks.error());
                }
                return TextureImage{std::move(*blocks)};
            }
            auto read = cooked->ReadRgba(options.mips);
            if (!read) {
                return unused(read.error());
            }
            MipChain chain(read->image.width, read->image.height, read->levelCount, std::move(read->mipPixels));
            return TextureImage{RgbaLevels{std::move(read->image), std::move(chain)}};
        }

    }  // namespace

    TextureLoadOptions MakeTextureLoadOptions(PoolString path, Optional<TextureBlockFormat> blockFormat) {
        const TextureLibrary& library = CoreManager::GetTextureLibrary();
        const bool data = IsDataTexturePath(path.ToStringView());
        const PoolString file = data ? PoolString::Intern(TextureFilePath(path.ToStringView())) : path;
        return {library.MipsFor(file), !data && library.CompressFor(file), blockFormat, data ? TexelContent::Data : TexelContent::Color};
    }

    std::expected<TextureImage, String> ReadTextureImage(PoolString path, const TextureLoadOptions& options) {
        const auto realPath = CoreManager::GetFileSystem().ResolveContentPath(TextureFilePath(path.ToStringView()));
        // At once: a cooked sibling is not to be looked for beside nothing
        if (realPath.Empty()) {
            return std::unexpected(Format("failed to load image '{}': cannot open the file", path.ToStringView()));
        }
        if (options.useCooked) {
            if (Optional<TextureImage> cooked = ReadCookedImage(realPath, options)) {
                return std::move(*cooked);
            }
        }
        auto image = ReadImageFile(realPath);
        if (!image) {
            return std::unexpected(Format("failed to load image '{}': {}", path.ToStringView(), image.error()));
        }
        MipChain chain(image->pixels.data(), image->width, image->height, options.mips, options.content);
        return TextureImage{RgbaLevels{std::move(*image), std::move(chain)}};
    }

    ImageLoadJob::ImageLoadJob(PoolString path, TextureUpload upload, Optional<TextureBlockFormat> blockFormat)
        : _path(path), _options(MakeTextureLoadOptions(path, blockFormat)), _upload(upload), _image(std::unexpect) {}

    void ImageLoadJob::Decode() {
        BE_PROFILE_SCOPE("ImageLoadJob::Decode");
        _image = ReadTextureImage(_path, _options);
    }

    size_t ImageLoadJob::UploadBytes() const {
        if (!_image) {
            return 0;
        }
        if (const BlockImage* blocks = std::get_if<BlockImage>(&*_image)) {
            return blocks->blocks.size();
        }
        const RgbaLevels& rgba = std::get<RgbaLevels>(*_image);
        return static_cast<size_t>(MipChain::ChainBytes(rgba.image.width, rgba.image.height, rgba.chain.GetLevelCount()));
    }

    IntrusivePtr<IResource> ImageLoadJob::Finish() {
        return _upload(_path, _image);
    }

    IntrusivePtr<IResource> LoadImageTexture(PoolString path, TextureUpload upload, Optional<TextureBlockFormat> blockFormat) {
        ImageLoadJob job(path, upload, blockFormat);
        job.Decode();
        return job.Finish();
    }

}  // namespace BECore
