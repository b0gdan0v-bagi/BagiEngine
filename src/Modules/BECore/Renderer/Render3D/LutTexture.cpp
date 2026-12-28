#include "LutTexture.h"

#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/IRenderer.h>

namespace BECore {

    namespace {

        constexpr uint32_t kMaxLutWidth = kMaxLutSize * kMaxLutSize;
        constexpr size_t kMaxLutFileBytes = size_t{16} * 1024 * 1024;  // a 4096 x 64 PNG is far below; a file past this is no strip

    }  // namespace

    bool IsLutStrip(uint32_t width, uint32_t height) {
        return height >= kMinLutSize && height <= kMaxLutSize && width == height * height;
    }

    std::expected<IntrusivePtr<ITexture>, String> LoadLutTexture(IRenderer& renderer, PoolString path) {
        const Path realPath = CoreManager::GetFileSystem().ResolveContentPath(path.ToStringView());
        if (realPath.Empty()) {
            return std::unexpected(Format("the colour table '{}' is not a file", path.ToStringView()));
        }
        const std::expected<Vector<uint8_t>, String> bytes = ReadFileBytes(realPath, kMaxLutFileBytes);
        if (!bytes) {
            return std::unexpected(Format("the colour table '{}' cannot be read: {}", path.ToStringView(), bytes.error()));
        }
        std::expected<PixelBuffer, String> pixels = renderer.DecodeImage({bytes->data(), bytes->size()}, kMaxLutWidth);
        if (!pixels) {
            return std::unexpected(Format("the colour table '{}' is not an image: {}", path.ToStringView(), pixels.error()));
        }
        if (!IsLutStrip(pixels->width, pixels->height)) {
            return std::unexpected(Format("the colour table '{}' is {} x {}, not a strip of N slices of N x N colours (N x N wide, N high, N from {} to {})", path.ToStringView(), pixels->width,
                                          pixels->height, kMinLutSize, kMaxLutSize));
        }
        IntrusivePtr<ITexture> texture = renderer.CreateDataTexture(pixels->rgba.data(), pixels->width, pixels->height);
        if (!texture) {
            return std::unexpected(Format("the renderer made no texture of the colour table '{}'", path.ToStringView()));
        }
        return texture;
    }

}  // namespace BECore
