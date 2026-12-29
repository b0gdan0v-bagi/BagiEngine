#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /**
     * @brief The pixels of the image file @p path of the content, or the sentence that says why there are none.
     *
     * @param what starts the sentence ("the colour table")
     * @param maxBytes the largest file that is read
     * @param maxSide the largest side that is decoded
     */
    [[nodiscard]] std::expected<PixelBuffer, String> DecodeContentImage(IRenderer& renderer, PoolString path, StringView what, size_t maxBytes, uint32_t maxSide);

}  // namespace BECore
