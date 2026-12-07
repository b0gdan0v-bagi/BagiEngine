#pragma once

#include <BECore/Renderer/IRenderer.h>
#include <SDL3_image/SDL_image.h>
#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace BECore::Tests {

    /// The pixels of a PNG file in memory, as the engine's RGBA layout; empty when SDL cannot read it
    inline PixelBuffer DecodePng(const Vector<uint8_t>& png) {
        PixelBuffer image;
        SDL_Surface* loaded = IMG_Load_IO(SDL_IOFromConstMem(png.data(), png.size()), true);
        if (loaded == nullptr) {
            return image;
        }
        SDL_Surface* rgba = SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGBA32);
        SDL_DestroySurface(loaded);
        if (rgba == nullptr) {
            return image;
        }
        image.width = static_cast<uint32_t>(rgba->w);
        image.height = static_cast<uint32_t>(rgba->h);
        const size_t rowBytes = static_cast<size_t>(rgba->w) * 4;
        image.rgba.resize(rowBytes * static_cast<size_t>(rgba->h));
        for (int row = 0; row < rgba->h; ++row) {
            const auto* source = static_cast<const uint8_t*>(rgba->pixels) + static_cast<size_t>(row) * static_cast<size_t>(rgba->pitch);
            std::copy_n(source, rowBytes, image.rgba.begin() + static_cast<ptrdiff_t>(static_cast<size_t>(row) * rowBytes));
        }
        SDL_DestroySurface(rgba);
        return image;
    }

}  // namespace BECore::Tests
