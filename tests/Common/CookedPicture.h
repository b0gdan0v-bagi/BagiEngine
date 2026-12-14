#pragma once

#include <BECore/File/File.h>
#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <Common/GpuBlockCases.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <CoreSDL/CookedTexture.h>
#include <CoreSDL/ImageFile.h>
#include <CoreSDL/SDLScreenshot.h>
#include <TextureCook/TextureEncoder.h>
#include <cstdint>
#include <gtest/gtest.h>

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

    /// Writes @p picture into @p folder as a PNG with its cooked file beside it; the path of the PNG, empty (a test failure) when either fails
    inline String WriteCookedPicture(const TestTempFolder& folder, const char* name, const RgbaImage& picture) {
        const std::expected<PngImage, String> png = EncodePng(PixelBuffer{picture.width, picture.height, picture.pixels}, 0);
        if (!png) {
            ADD_FAILURE() << png.error().c_str();
            return {};
        }
        const String path = folder.Write(name, String(reinterpret_cast<const char*>(png->bytes.data()), png->bytes.size()));
        const MipChain chain(picture.pixels.data(), picture.width, picture.height, TextureMips::Full());
        const auto cooked = EncodeCookedTexture(picture, chain, CookedSourceKey({png->bytes.data(), png->bytes.size()}, TextureMips::Full()));
        if (!cooked) {
            ADD_FAILURE() << cooked.error().c_str();
            return {};
        }
        const auto written = WriteFileAtomically(CookedTexturePath(path), {cooked->data(), cooked->size()}, WriteDurability::Flushed);
        if (!written) {
            ADD_FAILURE() << written.error().c_str();
            return {};
        }
        return path;
    }

    /// ExpectBlockFormatsDraw() over pictures cooked here
    inline void ExpectBlockFormatsDraw(const BlockBackend& backend) {
        // Its last levels are 2 x 2 and 1 x 1
        constexpr uint32_t kSmallSide = 8;
        constexpr Color kFlat{200, 60, 120, 255};

        const TestTempFolder folder("cooked_blocks");
        const String file = WriteCookedPicture(folder, "picture.png", MakeCookPicture(kBlockFrameSide, kBlockFrameSide));
        RgbaImage flat{kSmallSide, kSmallSide, {}};
        for (uint32_t pixel = 0; pixel < kSmallSide * kSmallSide; ++pixel) {
            flat.pixels.insert(flat.pixels.end(), {kFlat.r, kFlat.g, kFlat.b, kFlat.a});
        }
        ExpectBlockFormatsDraw(backend, file, WriteCookedPicture(folder, "flat.png", flat));
    }

}  // namespace BECore::Tests
