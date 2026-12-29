#include "LutTexture.h"

#include <BECore/Renderer/ContentImage.h>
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
        const std::expected<PixelBuffer, String> pixels = DecodeContentImage(renderer, path, "the colour table", kMaxLutFileBytes, kMaxLutWidth);
        if (!pixels) {
            return std::unexpected(pixels.error());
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
