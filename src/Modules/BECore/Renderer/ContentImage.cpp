#include "ContentImage.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Resource/ContentRead.h>

namespace BECore {

    std::expected<PixelBuffer, String> DecodeContentImage(IRenderer& renderer, PoolString path, StringView what, size_t maxBytes, uint32_t maxSide) {
        const auto bytes = ReadContentBytes(CoreManager::GetFileSystem(), path.ToStringView(), maxBytes);
        if (!bytes) {
            return std::unexpected(DescribeContentReadError(what, path.ToStringView(), bytes.error()));
        }
        std::expected<PixelBuffer, String> pixels = renderer.DecodeImage({bytes->data(), bytes->size()}, maxSide);
        if (!pixels) {
            return std::unexpected(Format("{} '{}' is not an image: {}", what, path.ToStringView(), pixels.error()));
        }
        return pixels;
    }

}  // namespace BECore
