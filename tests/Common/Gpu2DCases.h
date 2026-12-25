#pragma once

// The cases of the 2D draws of IRenderer on a GPU backend, which blends in linear light into sRGB targets. The tests of the GPU backends call
// them, so they expect the same pixels of each: every case takes a started backend with a back buffer of GpuPass::kWidth x kHeight.

#include <BECore/Math/Color.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/MipChain.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <Common/FrameCapture.h>
#include <Common/GpuPassCases.h>
#include <cstddef>
#include <cstdint>
#include <gtest/gtest.h>

namespace BECore::Tests::Gpu2D {

    using GpuPass::Encode;
    using GpuPass::kBackground;
    using GpuPass::kGreen;
    using GpuPass::kGrey;
    using GpuPass::kHeight;
    using GpuPass::kOrange;
    using GpuPass::kTargetHeight;
    using GpuPass::kTargetWidth;
    using GpuPass::kWidth;

    // What the blend modes are drawn with: Add adds the first, Multiply scales by the second
    inline const Color kAdded{150, 60, 0, 255};
    inline const Color kFactor{255, 128, 0, 255};

    // The picture of the cases of the mip chain, and the side it is shrunk to: an eighth, which is level 3
    inline constexpr uint32_t kLargeSide = 64;
    inline constexpr float kShrunkSide = 8.0f;

    // What kAdded and kFactor make of kGrey in linear light, as the target encodes it
    inline Color AddedOverGrey() {
        const float grey = SrgbToLinear(kGrey.r);
        return {Encode(grey + SrgbToLinear(kAdded.r)), Encode(grey + SrgbToLinear(kAdded.g)), kGrey.b, 255};
    }

    inline Color MultipliedGrey() {
        return {kGrey.r, Encode(SrgbToLinear(kGrey.g) * SrgbToLinear(kFactor.g)), 0, 255};
    }

    inline void DrawRect(IRenderer& backend, const Rect& rect, const Color& color, BlendMode blend) {
        const ScopedBlendMode mode(backend, blend);
        backend.DrawFilledRect(rect.x, rect.y, rect.w, rect.h, color);
    }

    inline Vector<uint8_t> MakeLargePixels(FunctionRef<Color(uint32_t column, uint32_t row)> texel) {
        Vector<uint8_t> pixels;
        pixels.reserve(size_t{kLargeSide} * kLargeSide * kPixelChannels);
        for (uint32_t row = 0; row < kLargeSide; ++row) {
            for (uint32_t column = 0; column < kLargeSide; ++column) {
                const Color color = texel(column, row);
                pixels.insert(pixels.end(), {color.r, color.g, color.b, color.a});
            }
        }
        return pixels;
    }

    inline IntrusivePtr<ITexture> MakeLargeTexture(IRenderer& backend, FunctionRef<Color(uint32_t column, uint32_t row)> texel) {
        const Vector<uint8_t> pixels = MakeLargePixels(texel);
        return backend.CreateTexture(pixels.data(), kLargeSide, kLargeSide);
    }

    inline void ExpectARectToCoverItsPixelsFromTheTopLeftCorner(IRenderer& backend) {
        const PixelBuffer image = CaptureFrame(backend, kBackground, [&backend] { backend.DrawFilledRect(8.0f, 4.0f, 24.0f, 12.0f, kOrange); });
        ExpectPixel(image, 9, 5, kOrange);
        ExpectPixel(image, 30, 14, kOrange);
        ExpectPixel(image, 5, 5, kBackground);
        ExpectPixel(image, 35, 10, kBackground);
        ExpectPixel(image, 20, 1, kBackground);
        ExpectPixel(image, 20, 19, kBackground);
        ExpectPixel(image, 20, kHeight - 8, kBackground);  // where the rect would be with the origin at the bottom
    }

    inline void ExpectATranslucentRectToBlendInLinearSpace(IRenderer& backend) {
        const PixelBuffer image = CaptureFrame(backend, Color{0, 0, 255, 255}, [&backend] { backend.DrawFilledRect(8.0f, 8.0f, 24.0f, 24.0f, Color{255, 0, 0, 128}); });
        // Half of each in linear light, encoded to sRGB again; a blend of the sRGB values would give 128 and 127
        ExpectPixel(image, 20, 20, Color{188, 0, 187, 255});
    }

    inline void ExpectATextureFromPixelsTheRightWayUpAndTinted(IRenderer& backend) {
        // Four blocks of 4 x 4 texels: red, green, blue, white
        constexpr uint32_t kTextureSize = 8;
        const Array<Color, 4> blocks{Color{255, 0, 0, 255}, Color{0, 255, 0, 255}, Color{0, 0, 255, 255}, Color{255, 255, 255, 255}};
        Vector<uint8_t> pixels;
        for (uint32_t row = 0; row < kTextureSize; ++row) {
            for (uint32_t column = 0; column < kTextureSize; ++column) {
                const Color& color = blocks[(row / (kTextureSize / 2)) * 2 + column / (kTextureSize / 2)];
                for (const uint8_t channel : {color.r, color.g, color.b, color.a}) {
                    pixels.push_back(channel);
                }
            }
        }
        const IntrusivePtr<ITexture> texture = backend.CreateTexture(pixels.data(), kTextureSize, kTextureSize);
        ASSERT_TRUE(texture);

        const PixelBuffer image = CaptureFrame(backend, kBackground, [&backend, &texture] { backend.DrawTexture(*texture, nullptr, 8.0f, 8.0f, 32.0f, 32.0f, Color{255, 128, 255, 255}); });
        // The middle of each block; the tint halves the green channel (in linear light, so the value comes back as the tint's)
        ExpectPixel(image, 16, 16, Color{255, 0, 0, 255});
        ExpectPixel(image, 32, 16, Color{0, 128, 0, 255});
        ExpectPixel(image, 16, 32, Color{0, 0, 255, 255});
        ExpectPixel(image, 32, 32, Color{255, 128, 255, 255});
        ExpectPixel(image, 48, 24, kBackground);
    }

    inline void ExpectAShrunkTextureToShowTheAverageOfItsTexels(IRenderer& backend) {
        // Blocks of 8 x 8 texels, white with a black middle of 4 x 4: the one bilinear tap in the middle of a block reads black
        const IntrusivePtr<ITexture> texture = MakeLargeTexture(backend, [](uint32_t column, uint32_t row) {
            const bool middle = column % 8 >= 2 && column % 8 < 6 && row % 8 >= 2 && row % 8 < 6;
            return middle ? Color{0, 0, 0, 255} : Color{255, 255, 255, 255};
        });
        ASSERT_TRUE(texture);

        const PixelBuffer image = CaptureFrame(backend, kBackground, [&] { backend.DrawTexture(*texture, nullptr, 8.0f, 8.0f, kShrunkSide, kShrunkSide); });
        // Three quarters of white in linear light
        const Color average{225, 225, 225, 255};
        ExpectPixel(image, 9, 9, average);
        ExpectPixel(image, 12, 12, average);
        ExpectPixel(image, 14, 10, average);
    }

    /// Every level of the chain of a texture of @p width x @p height, drawn at its own size, has the middle of each quarter of the picture in
    /// its place. The levels whose quarters are too small to sample are left out.
    inline void ExpectEveryLevelOfATextureToShowItsPicture(IRenderer& backend, uint32_t width, uint32_t height) {
        SCOPED_TRACE(::testing::Message() << "a texture of " << width << " x " << height);
        constexpr uint32_t kSmallestSide = 16;
        constexpr float kCell = 16.0f;  // of the frame, in which one quarter is looked at
        const Array<Color, 4> quarters{Color{255, 0, 0, 255}, Color{0, 255, 0, 255}, Color{0, 0, 255, 255}, Color{255, 255, 255, 255}};
        Vector<uint8_t> pixels;
        pixels.reserve(size_t{width} * height * kPixelChannels);
        for (uint32_t row = 0; row < height; ++row) {
            for (uint32_t column = 0; column < width; ++column) {
                const Color& color = quarters[(row * 2 < height ? 0 : 2) + (column * 2 < width ? 0 : 1)];
                pixels.insert(pixels.end(), {color.r, color.g, color.b, color.a});
            }
        }
        const IntrusivePtr<ITexture> texture = backend.CreateTexture(pixels.data(), width, height);
        ASSERT_TRUE(texture);
        for (uint32_t level = 0; level < texture->GetMipLevelCount(); ++level) {
            const uint32_t shownWidth = MipChain::LevelSide(width, level);
            const uint32_t shownHeight = MipChain::LevelSide(height, level);
            if (shownWidth < kSmallestSide || shownHeight < kSmallestSide) {
                continue;
            }
            SCOPED_TRACE(::testing::Message() << "level " << level);
            // A level may be larger than the frame: each quarter gets a cell of it, with the level moved so that its middle is the cell's
            const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
                for (uint32_t quarter = 0; quarter < quarters.size(); ++quarter) {
                    const float cellX = kCell * static_cast<float>(quarter);
                    const auto middleX = static_cast<float>(shownWidth * (1 + quarter % 2 * 2) / 4);
                    const auto middleY = static_cast<float>(shownHeight * (1 + quarter / 2 * 2) / 4);
                    backend.PushClipRect(Rect{cellX, 0.0f, kCell, kCell});
                    backend.DrawTexture(*texture, nullptr, cellX + kCell * 0.5f - middleX, kCell * 0.5f - middleY, static_cast<float>(shownWidth), static_cast<float>(shownHeight));
                    backend.PopClipRect();
                }
            });
            for (uint32_t quarter = 0; quarter < quarters.size(); ++quarter) {
                const auto cellMiddle = static_cast<uint32_t>(kCell * 0.5f);
                ExpectPixel(image, static_cast<uint32_t>(kCell) * quarter + cellMiddle, cellMiddle, quarters[quarter]);
            }
        }
    }

    /// Widths at which Intel's driver shows some levels wrong without the workaround (VulkanDevice::GetSampledImageExtraUsage()), and 256, at which it does not
    inline void ExpectEveryLevelToShowItsPictureAtTheWidthsIntelFails(IRenderer& backend) {
        constexpr uint32_t kTextureHeight = 256;
        for (const uint32_t width : {256u, 260u, 323u, 388u, 1028u}) {
            ExpectEveryLevelOfATextureToShowItsPicture(backend, width, kTextureHeight);
        }
    }

    inline void ExpectAShrunkCheckerOfTransparentTexelsNotToBeDarkened(IRenderer& backend) {
        const IntrusivePtr<ITexture> texture = MakeLargeTexture(backend, [](uint32_t column, uint32_t row) { return (column + row) % 2 == 0 ? Color{255, 0, 0, 255} : Color{0, 0, 0, 0}; });
        ASSERT_TRUE(texture);

        const PixelBuffer image = CaptureFrame(backend, Color{0, 0, 255, 255}, [&] { backend.DrawTexture(*texture, nullptr, 8.0f, 8.0f, kShrunkSide, kShrunkSide); });
        // Red at half alpha over blue, blended in linear light; the black of the transparent texels is no part of it
        const Color half{188, 0, 187, 255};
        ExpectPixel(image, 9, 9, half);
        ExpectPixel(image, 12, 12, half);
    }

    inline void ExpectADataTextureToBeSampledAsItsValues(IRenderer& backend) {
        constexpr Color kHalf{128, 128, 128, 255};
        const Vector<uint8_t> flat = MakeLargePixels([&](uint32_t, uint32_t) { return kHalf; });
        // Averaged as numbers a checker of 0 and 255 is kHalf; averaged as a colour, in linear light, its levels would hold 188
        const Vector<uint8_t> checker = MakeLargePixels([](uint32_t column, uint32_t row) { return (column + row) % 2 == 0 ? Color{255, 255, 255, 255} : Color{0, 0, 0, 255}; });
        const IntrusivePtr<ITexture> data = backend.CreateDataTexture(flat.data(), kLargeSide, kLargeSide);
        const IntrusivePtr<ITexture> color = backend.CreateTexture(flat.data(), kLargeSide, kLargeSide);
        const IntrusivePtr<ITexture> shrunk = backend.CreateDataTexture(checker.data(), kLargeSide, kLargeSide);
        ASSERT_TRUE(data && color && shrunk);

        const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
            backend.DrawTexture(*data, nullptr, 8.0f, 8.0f, 16.0f, 16.0f);
            backend.DrawTexture(*color, nullptr, 32.0f, 8.0f, 16.0f, 16.0f);
            backend.DrawTexture(*shrunk, nullptr, 8.0f, 32.0f, kShrunkSide, kShrunkSide);
        });
        // A value reaches the sRGB target as light and is encoded there; a colour is decoded first and comes back as it was
        const uint8_t encoded = Encode(static_cast<float>(kHalf.r) / 255.0f);
        const Color lighter{encoded, encoded, encoded, 255};
        ExpectPixel(image, 16, 16, lighter);
        ExpectPixel(image, 40, 16, kHalf);
        ExpectPixel(image, 12, 36, lighter);
    }

    inline void ExpectATriangleOfDrawGeometryToFillItsHalfOfTheSquare(IRenderer& backend) {
        const Array<GeometryVertex, 3> vertices{{{0.0f, 4.0f, kGreen, 0.0f, 0.0f}, {40.0f, 4.0f, kGreen, 0.0f, 0.0f}, {0.0f, 44.0f, kGreen, 0.0f, 0.0f}}};
        const Array<int, 3> indices{0, 1, 2};
        const PixelBuffer image = CaptureFrame(backend, kBackground, [&] { backend.DrawGeometry(nullptr, vertices, indices, 8.0f, 0.0f); });
        ExpectPixel(image, 12, 10, kGreen);
        ExpectPixel(image, 40, 7, kGreen);
        ExpectPixel(image, 11, 36, kGreen);
        ExpectPixel(image, 40, 36, kBackground);  // beyond the long edge
        ExpectPixel(image, 4, 10, kBackground);   // left of the translation
    }

    inline void ExpectAClipRectToCutTheDrawsInsideItOnly(IRenderer& backend) {
        const PixelBuffer image = CaptureFrame(backend, kBackground, [&backend] {
            backend.PushClipRect(Rect{16.0f, 8.0f, 16.0f, 16.0f});
            backend.DrawFilledRect(0.0f, 0.0f, kWidth, kHeight, kOrange);
            backend.PopClipRect();
            backend.DrawFilledRect(48.0f, 32.0f, 8.0f, 8.0f, kGreen);
        });
        ExpectPixel(image, 17, 9, kOrange);
        ExpectPixel(image, 30, 22, kOrange);
        ExpectPixel(image, 13, 16, kBackground);
        ExpectPixel(image, 35, 16, kBackground);
        ExpectPixel(image, 24, 5, kBackground);
        ExpectPixel(image, 24, 27, kBackground);
        ExpectPixel(image, 52, 36, kGreen);
    }

    inline void ExpectEveryFrameToReadBackItsOwnPicture(IRenderer& backend, uint32_t framesInFlight) {
        const int frames = static_cast<int>(framesInFlight) * 2 + 1;
        // Frames nobody reads back follow each other with no wait for the last submit, only for the one that frees the slot
        for (int frame = 0; frame < frames; ++frame) {
            backend.BeginFrame(kOrange);
            backend.DrawFilledRect(0.0f, 0.0f, kWidth, kHeight, kGreen);
            backend.Present();
        }
        for (int frame = 0; frame < frames; ++frame) {
            SCOPED_TRACE(::testing::Message() << "frame " << frame);
            const Color clear{static_cast<uint8_t>(40 * frame), 20, 90, 255};
            const Color rect{10, static_cast<uint8_t>(250 - 40 * frame), 120, 255};
            const float x = 4.0f + 8.0f * static_cast<float>(frame);
            const PixelBuffer image = CaptureFrame(backend, clear, [&] { backend.DrawFilledRect(x, 8.0f, 6.0f, 6.0f, rect); });
            ExpectPixel(image, static_cast<uint32_t>(x) + 3, 11, rect);
            ExpectPixel(image, 32, 32, clear);
        }
    }

    inline void ExpectARenderTargetToLeaveTheBackBufferToTheDrawsAfterIt(IRenderer& backend, uint32_t framesInFlight) {
        constexpr uint32_t kTargetSize = 32;
        const IntrusivePtr<IRenderTarget> target = backend.CreateRenderTarget(kTargetSize, kTargetSize);
        ASSERT_TRUE(target);
        for (uint32_t frame = 0; frame <= framesInFlight; ++frame) {
            SCOPED_TRACE(::testing::Message() << "frame " << frame);
            const PixelBuffer image = CaptureFrame(backend, kBackground, [&backend, &target] {
                backend.Clear(kGreen);
                backend.SetRenderTarget(target.Get());
                EXPECT_EQ(backend.GetOutputWidth(), static_cast<float>(kTargetSize));
                backend.DrawFilledRect(0.0f, 0.0f, 16.0f, 16.0f, kOrange);
                backend.UnsetRenderTarget();
                EXPECT_EQ(backend.GetOutputWidth(), static_cast<float>(kWidth));
                backend.DrawFilledRect(40.0f, 24.0f, 16.0f, 16.0f, kOrange);
            });
            ExpectPixel(image, 8, 8, kBackground);
            ExpectPixel(image, 24, 24, kBackground);
            ExpectPixel(image, 48, 32, kOrange);
        }
    }

    inline void ExpectTheBlendModeOfADrawToCombineItInLinearLight(IRenderer& backend) {
        const Array<uint8_t, kPixelChannels> pixel{255, 255, 255, 255};
        const IntrusivePtr<ITexture> white = backend.CreateTexture(pixel.data(), 1, 1);
        ASSERT_TRUE(white);

        const PixelBuffer image = CaptureFrame(backend, kGrey, [&] {
            DrawRect(backend, {0.0f, 0.0f, 16.0f, 16.0f}, kAdded, BlendMode::Add);
            DrawRect(backend, {16.0f, 0.0f, 16.0f, 16.0f}, kFactor, BlendMode::Multiply);
            // Alpha 0 leaves the target alone
            DrawRect(backend, {32.0f, 0.0f, 16.0f, 16.0f}, Color{0, 0, 0, 0}, BlendMode::Multiply);
            DrawRect(backend, {48.0f, 0.0f, 16.0f, 16.0f}, kAdded, BlendMode::Alpha);
            const ScopedBlendMode add(backend, BlendMode::Add);
            backend.DrawTexture(*white, nullptr, 0.0f, 24.0f, 16.0f, 16.0f, kAdded);
        });
        ExpectPixel(image, 8, 8, AddedOverGrey());
        ExpectPixel(image, 24, 8, MultipliedGrey());
        ExpectPixel(image, 40, 8, kGrey);
        ExpectPixel(image, 56, 8, kAdded);
        ExpectPixel(image, 8, 32, AddedOverGrey());
    }

    inline void ExpectThe2DDrawsAfterAPassToKeepTheirBlendAndClip(IRenderer& backend, uint32_t framesInFlight) {
        const GpuPass::Painter painter(backend);
        ASSERT_TRUE(painter.device);
        const IntrusivePtr<IGpuDepthTexture> depth = painter.device->CreateDepthTexture(kWidth, kHeight);
        const IntrusivePtr<Mesh> middle = painter.Quad(-0.25f, -0.5f, 0.25f, 0.5f);

        for (uint32_t frame = 0; frame <= framesInFlight; ++frame) {
            SCOPED_TRACE(::testing::Message() << "frame " << frame);
            const PixelBuffer image = CaptureFrame(backend, kGrey, [&] {
                backend.PushClipRect(Rect{0.0f, 0.0f, 20.0f, static_cast<float>(kHeight)});
                DrawRect(backend, {0.0f, 0.0f, 32.0f, 12.0f}, kAdded, BlendMode::Add);
                painter.Paint(GpuPass::LoadingPass(depth.Get()), *middle, kGreen);
                // The blend mode and the clip of the draw before the pass, on a command buffer the pass has bound its own state in
                DrawRect(backend, {0.0f, 36.0f, 32.0f, 12.0f}, kAdded, BlendMode::Add);
                backend.PopClipRect();
                DrawRect(backend, {48.0f, 36.0f, 16.0f, 12.0f}, kFactor, BlendMode::Multiply);
            });
            ExpectPixel(image, 8, 6, AddedOverGrey());
            ExpectPixel(image, 26, 6, kGrey);
            ExpectPixel(image, 32, 24, kGreen);
            ExpectPixel(image, 8, 42, AddedOverGrey());
            ExpectPixel(image, 26, 42, kGrey);
            ExpectPixel(image, 56, 42, MultipliedGrey());
        }
    }

    /// @p readTarget gives the pixels of a render target of the backend
    inline void ExpectATargetAndTheBackBufferToTakeTheDrawsInTheirOwnPixels(IRenderer& backend, uint32_t framesInFlight, FunctionRef<PixelBuffer(IRenderTarget&)> readTarget) {
        const IntrusivePtr<IRenderTarget> target = backend.CreateRenderTarget(kTargetWidth, kTargetHeight);
        ASSERT_TRUE(target);
        for (uint32_t frame = 0; frame <= framesInFlight; ++frame) {
            SCOPED_TRACE(::testing::Message() << "frame " << frame);
            const PixelBuffer back = CaptureFrame(backend, kGrey, [&] {
                backend.Clear(kGrey);
                backend.SetRenderTarget(target.Get());
                DrawRect(backend, {32.0f, 20.0f, 16.0f, 12.0f}, kAdded, BlendMode::Add);
                backend.UnsetRenderTarget();
                DrawRect(backend, {48.0f, 36.0f, 16.0f, 12.0f}, kAdded, BlendMode::Add);
            });
            // The far corner of each, so that a draw mapped by the size of the other one misses it
            ExpectPixel(back, 62, 46, AddedOverGrey());
            ExpectPixel(back, 46, 30, kGrey);
            const PixelBuffer drawn = readTarget(*target);
            ExpectPixel(drawn, 46, 30, AddedOverGrey());
            ExpectPixel(drawn, 30, 18, kGrey);
        }
    }

    inline void ExpectBatchingToChangeNoPixel(IRenderer& backend) {
        const IntrusivePtr<ITexture> texture = MakeLargeTexture(backend, [](uint32_t column, uint32_t row) { return column < row ? kOrange : kGreen; });
        ASSERT_TRUE(texture);
        const Array<GeometryVertex, 3> vertices{{{0.0f, 0.0f, kAdded, 0.0f, 0.0f}, {20.0f, 0.0f, kFactor, 0.0f, 0.0f}, {0.0f, 20.0f, kGreen, 0.0f, 0.0f}}};
        const Array<int, 3> indices{0, 1, 2};
        const auto scene = [&] {
            backend.DrawFilledRect(2.0f, 2.0f, 20.0f, 20.0f, kOrange);
            backend.DrawFilledRect(12.0f, 12.0f, 20.0f, 20.0f, Color{255, 255, 255, 100});
            backend.DrawTexture(*texture, nullptr, 30.0f, 2.0f, 16.0f, 16.0f);
            backend.DrawTransformedTexture(*texture, nullptr, 44.0f, 20.0f, 16.0f, 12.0f, Color{255, 255, 255, 200}, DrawTransform{30.0f, 52.0f, 26.0f, true, false});
            DrawRect(backend, {4.0f, 26.0f, 24.0f, 12.0f}, kAdded, BlendMode::Add);
            DrawRect(backend, {20.0f, 30.0f, 24.0f, 12.0f}, kFactor, BlendMode::Multiply);
            backend.PushClipRect(Rect{40.0f, 36.0f, 12.0f, 8.0f});
            backend.DrawGeometry(nullptr, vertices, indices, 36.0f, 30.0f);
            backend.PopClipRect();
        };

        backend.SetBatchingEnabled(false);
        backend.TakeRenderCounters();
        const PixelBuffer unbatched = CaptureFrame(backend, kBackground, scene);
        const uint64_t unbatchedDraws = backend.TakeRenderCounters().drawCalls;
        backend.SetBatchingEnabled(true);
        const PixelBuffer batched = CaptureFrame(backend, kBackground, scene);
        EXPECT_LT(backend.TakeRenderCounters().drawCalls, unbatchedDraws);
        EXPECT_TRUE(batched.rgba == unbatched.rgba);
    }

    /// The backend batches from its start
    inline void ExpectABatchToBeOneDrawCallWithItsGeometryCountedOnce(IRenderer& backend) {
        RenderCounters counters;
        CaptureFrame(backend, kBackground, [&] {
            backend.TakeRenderCounters();
            for (int i = 0; i < 3; ++i) {
                backend.DrawFilledRect(8.0f * static_cast<float>(i), 0.0f, 6.0f, 6.0f, kOrange);
            }
            DrawRect(backend, {0.0f, 8.0f, 6.0f, 6.0f}, kAdded, BlendMode::Add);
            backend.Flush();
            counters = backend.TakeRenderCounters();
        });
        constexpr uint64_t kQuads = 4;
        EXPECT_EQ(counters.primitives, kQuads);
        EXPECT_EQ(counters.drawCalls, 2u);
        EXPECT_EQ(counters.triangles, kQuads * 2);
        EXPECT_EQ(counters.textureSwitches, 0u);
        EXPECT_EQ(counters.geometryUploadBytes, kQuads * (4 * sizeof(GeometryVertex) + 6 * sizeof(uint32_t)));
    }

}  // namespace BECore::Tests::Gpu2D
