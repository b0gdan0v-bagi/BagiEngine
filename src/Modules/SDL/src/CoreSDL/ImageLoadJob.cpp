#include "ImageLoadJob.h"

#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Resource/TextureLibrary.h>

namespace BECore {

    std::expected<TextureImage, String> ReadTextureImage(PoolString path, TextureMips mips) {
        const auto realPath = CoreManager::GetFileSystem().ResolvePath(path.ToStringView());
        auto image = ReadImageFile(realPath);
        if (!image) {
            return std::unexpected(Format("failed to load image '{}': {}", path.ToStringView(), image.error()));
        }
        MipChain chain(image->pixels.data(), image->width, image->height, mips);
        return TextureImage{std::move(*image), std::move(chain)};
    }

    ImageLoadJob::ImageLoadJob(PoolString path, TextureUpload upload) : _path(path), _mips(CoreManager::GetTextureLibrary().MipsFor(path)), _upload(upload), _image(std::unexpect) {}

    void ImageLoadJob::Decode() {
        BE_PROFILE_SCOPE("ImageLoadJob::Decode");
        _image = ReadTextureImage(_path, _mips);
    }

    size_t ImageLoadJob::UploadBytes() const {
        return _image ? static_cast<size_t>(MipChain::ChainBytes(_image->image.width, _image->image.height, _image->chain.GetLevelCount())) : 0;
    }

    IntrusivePtr<IResource> ImageLoadJob::Finish() {
        return _upload(_path, _image);
    }

    IntrusivePtr<IResource> LoadImageTexture(PoolString path, TextureUpload upload) {
        ImageLoadJob job(path, upload);
        job.Decode();
        return job.Finish();
    }

}  // namespace BECore
