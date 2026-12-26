#pragma once

#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /**
     * @brief An 8-bit PNG of @p pixels, row after row from the top with no padding, of 1 (grey), 3 (RGB) or 4 (RGBA) channels
     *
     * A writer of its own because the one the engine links (SDL_image) writes RGBA only, and a picture of an order must be as small as it
     * can be: grey is a quarter of the bytes to compress.
     */
    [[nodiscard]] Vector<uint8_t> EncodeArtGenOrderPng(uint32_t width, uint32_t height, uint32_t channels, Span<const uint8_t> pixels);

}  // namespace BECore
