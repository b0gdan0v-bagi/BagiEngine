#pragma once

#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Types/Types.h>
#include <Common/FrameCapture.h>
#include <Common/Require.h>
#include <CoreSDL/ImageLoadJob.h>
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <gtest/gtest.h>

// The pictures of cooked textures that every GPU backend must draw. No encoder: a web page has none, so the caller names the files
namespace BECore::Tests {

    /// How the case of the block formats reaches a GPU backend
    struct BlockBackend {
        IRenderer& renderer;
        FunctionRef<bool(TextureBlockFormat)> samples;
        /// A texture of the backend from what was read of the picture, as its file loader makes one
        FunctionRef<IntrusivePtr<ITexture>(PoolString, const TextureImage&)> upload;
        /// The frame with the whole texture drawn at its top left corner, the given side in pixels
        FunctionRef<PixelBuffer(ITexture&, float)> draw;
    };

    /// Pictures with their cooked files beside them: what ExpectBlockFormatsDraw() takes
    struct BlockPictures {
        String picture;
        String flat;
    };

    /// The side of the frame ExpectBlockFormatsDraw() draws into
    inline constexpr uint32_t kBlockFrameSide = 64;

    /// Over the channels of the top left @p side by @p side pixels of two frames of kBlockFrameSide
    inline void ExpectFramesNear(const PixelBuffer& frame, const PixelBuffer& reference, uint32_t side) {
        // Far under what a wrong format, level, row order or colour space gives
        constexpr int32_t kLargest = 32;
        constexpr double kMean = 5.0;
        constexpr size_t kFrameBytes = static_cast<size_t>(kBlockFrameSide) * kBlockFrameSide * kBytesPerPixel;
        ASSERT_EQ(frame.rgba.size(), kFrameBytes);
        ASSERT_EQ(reference.rgba.size(), kFrameBytes);
        int32_t largest = 0;
        double sum = 0.0;
        for (uint32_t y = 0; y < side; ++y) {
            for (size_t x = 0; x < static_cast<size_t>(side) * kBytesPerPixel; ++x) {
                const size_t at = static_cast<size_t>(y) * kBlockFrameSide * kBytesPerPixel + x;
                const int32_t distance = std::abs(static_cast<int32_t>(At(frame.rgba, at)) - At(reference.rgba, at));
                largest = std::max(largest, distance);
                sum += distance;
            }
        }
        EXPECT_LE(largest, kLargest);
        EXPECT_LE(sum / (static_cast<double>(side) * side * kBytesPerPixel), kMean);
    }

    /**
     * One case for every GPU backend, over every block format it samples and not only the preferred one: the blocks of a cooked picture draw
     * as the picture's own RGBA8 levels do, level 0 and the one below it, in less memory; and the levels smaller than a block are there.
     * @p file is a picture of kBlockFrameSide a side with its cooked file beside it, @p flatFile a smaller one of one colour.
     */
    inline void ExpectBlockFormatsDraw(const BlockBackend& backend, StringView file, StringView flatFile) {
        // Further down a stripe of the picture (MakeCookPicture(), CookedPicture.h) is narrower than half a block, which ETC2 cannot hold
        constexpr uint32_t kComparedLevels = 2;
        constexpr int32_t kFlatBound = 8;

        const PoolString path = PoolString::Intern(file);
        const PoolString flatPath = PoolString::Intern(flatFile);

        const auto rgba = ReadTextureImage(path, {TextureMips::Full(), false, std::nullopt});
        ASSERT_TRUE(rgba.has_value()) << rgba.error().c_str();
        const IntrusivePtr<ITexture> reference = backend.upload(path, *rgba);
        ASSERT_TRUE(reference);
        const auto flatRgba = ReadTextureImage(flatPath, {TextureMips::Full(), false, std::nullopt});
        ASSERT_TRUE(flatRgba.has_value()) << flatRgba.error().c_str();
        const IntrusivePtr<ITexture> flatReference = backend.upload(flatPath, *flatRgba);
        ASSERT_TRUE(flatReference);

        size_t sampled = 0;
        for (const TextureBlockFormat format : EnumUtils<TextureBlockFormat>::Values()) {
            if (!backend.samples(format)) {
                continue;
            }
            ++sampled;
            SCOPED_TRACE(EnumUtils<TextureBlockFormat>::ToString(format).data());
            const auto blocks = ReadTextureImage(path, {TextureMips::Full(), true, format});
            ASSERT_TRUE(blocks.has_value() && std::holds_alternative<BlockImage>(*blocks));
            const uint64_t bytes = std::get<BlockImage>(*blocks).blocks.size();

            backend.renderer.TakeRenderCounters();
            const IntrusivePtr<ITexture> texture = backend.upload(path, *blocks);
            ASSERT_TRUE(texture);
            ASSERT_EQ(texture->GetState(), ResourceState::Loaded);
            EXPECT_EQ(backend.renderer.TakeRenderCounters().textureUploadBytes, bytes);
            EXPECT_EQ(texture->GetMemoryUsage(), bytes);
            EXPECT_LT(bytes * 3, reference->GetMemoryUsage());
            EXPECT_EQ(texture->GetMipLevelCount(), reference->GetMipLevelCount());
            for (uint32_t level = 0; level < kComparedLevels; ++level) {
                SCOPED_TRACE(level);
                const uint32_t side = kBlockFrameSide >> level;
                const PixelBuffer expected = backend.draw(*reference, static_cast<float>(side));
                ExpectFramesNear(backend.draw(*texture, static_cast<float>(side)), expected, side);
            }

            const auto small = ReadTextureImage(flatPath, {TextureMips::Full(), true, format});
            ASSERT_TRUE(small.has_value() && std::holds_alternative<BlockImage>(*small));
            const IntrusivePtr<ITexture> smallTexture = backend.upload(flatPath, *small);
            ASSERT_TRUE(smallTexture);
            for (const uint32_t side : {2u, 1u}) {
                SCOPED_TRACE(side);
                const PixelBuffer expected = backend.draw(*flatReference, static_cast<float>(side));
                const PixelBuffer frame = backend.draw(*smallTexture, static_cast<float>(side));
                ASSERT_EQ(frame.rgba.size(), expected.rgba.size());
                for (size_t channel = 0; channel < kBytesPerPixel; ++channel) {
                    EXPECT_LE(std::abs(static_cast<int32_t>(At(frame.rgba, channel)) - At(expected.rgba, channel)), kFlatBound);
                }
            }
            backend.renderer.WaitIdle();  // before the textures go
        }
        EXPECT_GT(sampled, 0u) << "the device reports no block format, so nothing was checked";
    }

}  // namespace BECore::Tests
