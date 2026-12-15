#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    class IRenderer;

    constexpr uint32_t kMinLutSize = 2;   ///< the smallest N of a strip: one node per end of each axis
    constexpr uint32_t kMaxLutSize = 64;  ///< 64 x 64 x 64 is a 4096 x 64 strip, the widest texture of the weakest target

    /// Whether an image of @p width x @p height is a colour grading strip: N slices of N x N colours side by side, so its height is N, its
    /// width N * N and N is kMinLutSize to kMaxLutSize (the layout is in `config/shaders/ColorGrade.slang`)
    [[nodiscard]] bool IsLutStrip(uint32_t width, uint32_t height);

    /**
     * @brief Reads the PNG or JPEG strip at the virtual path @p path and makes a data texture of it on @p renderer
     *
     * A data texture is sampled as the bytes are, with no sRGB decode: the table is looked up and interpolated on display values, so a table that
     * is linear in them is reproduced exactly between its nodes. The texture belongs to @p renderer and is lost with its device.
     *
     * @return why there is no texture: the error names @p path and says whether the file is missing or unreadable, is no image the renderer
     * decodes, is no strip (`IsLutStrip()`) or the renderer made no texture of it
     */
    [[nodiscard]] std::expected<IntrusivePtr<ITexture>, String> LoadLutTexture(IRenderer& renderer, PoolString path);

}  // namespace BECore
