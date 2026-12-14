#pragma once

#include <BECore/Types/Types.h>
#include <CoreSDL/ImageFile.h>
#include <cstdint>

namespace BECore::Tests {

    /**
     * A picture that a block format finds hard enough to tell a wrong one by: a smooth gradient of colour, a band of hard edges, and in the
     * right half alpha that goes from clear to opaque. The same pixels for the same size.
     */
    inline RgbaImage MakeCookPicture(uint32_t width, uint32_t height) {
        constexpr uint32_t kMax = 255;
        // Edges at multiples of it stay sharp two levels down, where a block can still hold what is around them
        constexpr uint32_t kStripe = 8;

        RgbaImage image;
        image.width = width;
        image.height = height;
        image.pixels.reserve(static_cast<size_t>(width) * height * kBytesPerPixel);
        for (uint32_t y = 0; y < height; ++y) {
            for (uint32_t x = 0; x < width; ++x) {
                const bool band = (y / kStripe) % 3 == 2;
                const bool stripe = (x / kStripe) % 2 == 0;
                image.pixels.push_back(static_cast<uint8_t>(band ? (stripe ? kMax : 0) : x * kMax / width));
                image.pixels.push_back(static_cast<uint8_t>(band ? (stripe ? 0 : kMax) : y * kMax / height));
                image.pixels.push_back(static_cast<uint8_t>(band ? 0 : kMax - x * kMax / width));
                image.pixels.push_back(static_cast<uint8_t>(x < width / 2 ? kMax : (x - width / 2) * kMax / (width - width / 2)));
            }
        }
        return image;
    }

}  // namespace BECore::Tests
