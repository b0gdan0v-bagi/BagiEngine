#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Renderer/MipChain.h>
#include <CoreVulkan/VulkanRendererBackend.h>
#include <Vulkan/VulkanTestSupport.h>

namespace BECore::Tests {

    namespace {

        // Not square, so that a swapped width and height shows
        constexpr uint32_t kWidth = 64;
        constexpr uint32_t kHeight = 48;
        const Color kBackground{40, 90, 200, 255};
        const Color kOrange{220, 120, 30, 255};
        const Color kGreen{20, 200, 60, 255};

        // The picture of the cases of the mip chain, and the side it is shrunk to: an eighth, which is level 3
        constexpr uint32_t kLargeSide = 64;
        constexpr float kShrunkSide = 8.0f;

        IntrusivePtr<ITexture> MakeLargeTexture(VulkanRendererBackend& backend, FunctionRef<Color(uint32_t column, uint32_t row)> texel) {
            Vector<uint8_t> pixels;
            pixels.reserve(size_t{kLargeSide} * kLargeSide * kPixelChannels);
            for (uint32_t row = 0; row < kLargeSide; ++row) {
                for (uint32_t column = 0; column < kLargeSide; ++column) {
                    const Color color = texel(column, row);
                    pixels.insert(pixels.end(), {color.r, color.g, color.b, color.a});
                }
            }
            return backend.CreateTexture(pixels.data(), kLargeSide, kLargeSide);
        }

    }  // namespace

    TEST(VulkanOffscreenPixelTest, AnEmptyFrameIsTheColourOfBeginFrameAtTheSizeAskedFor) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) {
            const PixelBuffer image = CaptureFrame(backend, kBackground, [] {});
            EXPECT_EQ(image.width, kWidth);
            EXPECT_EQ(image.height, kHeight);
            EXPECT_EQ(image.rgba.size(), size_t{kWidth} * kHeight * kPixelChannels);
            ExpectPixel(image, 0, 0, kBackground);
            ExpectPixel(image, kWidth - 1, kHeight - 1, kBackground);
        });
    }

    TEST(VulkanOffscreenPixelTest, ARectCoversItsPixelsFromTheTopLeftCorner) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) {
            const PixelBuffer image = CaptureFrame(backend, kBackground, [&backend] { backend.DrawFilledRect(8.0f, 4.0f, 24.0f, 12.0f, kOrange); });
            ExpectPixel(image, 9, 5, kOrange);
            ExpectPixel(image, 30, 14, kOrange);
            ExpectPixel(image, 5, 5, kBackground);
            ExpectPixel(image, 35, 10, kBackground);
            ExpectPixel(image, 20, 1, kBackground);
            ExpectPixel(image, 20, 19, kBackground);
            ExpectPixel(image, 20, kHeight - 8, kBackground);  // where the rect would be with the origin at the bottom
        });
    }

    TEST(VulkanOffscreenPixelTest, ATranslucentRectBlendsInLinearSpace) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) {
            const PixelBuffer image = CaptureFrame(backend, Color{0, 0, 255, 255}, [&backend] { backend.DrawFilledRect(8.0f, 8.0f, 24.0f, 24.0f, Color{255, 0, 0, 128}); });
            // Half of each in linear light, encoded to sRGB again; a blend of the sRGB values would give 128 and 127
            ExpectPixel(image, 20, 20, Color{188, 0, 187, 255});
        });
    }

    TEST(VulkanOffscreenPixelTest, ATextureFromPixelsIsDrawnTheRightWayUpAndTinted) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) {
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
        });
    }

    TEST(VulkanOffscreenPixelTest, ATextureHasItsWholeMipChainUnlessItAsksForNone) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) {
            const Vector<uint8_t> pixels(size_t{kLargeSide} * kLargeSide * kPixelChannels, 255);
            backend.TakeRenderCounters();
            const IntrusivePtr<ITexture> full = backend.CreateTexture(pixels.data(), kLargeSide, kLargeSide);
            const IntrusivePtr<ITexture> single = backend.CreateTexture(pixels.data(), kLargeSide, kLargeSide, TextureMips::None());
            ASSERT_TRUE(full);
            ASSERT_TRUE(single);

            EXPECT_EQ(full->GetMipLevelCount(), 7u);
            EXPECT_EQ(single->GetMipLevelCount(), 1u);
            const uint64_t fullBytes = MipChain::ChainBytes(kLargeSide, kLargeSide, 7);
            EXPECT_EQ(full->GetMemoryUsage(), fullBytes);
            EXPECT_EQ(single->GetMemoryUsage(), pixels.size());
            EXPECT_EQ(backend.TakeRenderCounters().textureUploadBytes, fullBytes + pixels.size());
        });
    }

    TEST(VulkanOffscreenPixelTest, AShrunkTextureShowsTheAverageOfItsTexels) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) {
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
        });
    }

    TEST(VulkanOffscreenPixelTest, AShrunkCheckerOfTransparentTexelsIsNotDarkened) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) {
            const IntrusivePtr<ITexture> texture = MakeLargeTexture(backend, [](uint32_t column, uint32_t row) { return (column + row) % 2 == 0 ? Color{255, 0, 0, 255} : Color{0, 0, 0, 0}; });
            ASSERT_TRUE(texture);

            const PixelBuffer image = CaptureFrame(backend, Color{0, 0, 255, 255}, [&] { backend.DrawTexture(*texture, nullptr, 8.0f, 8.0f, kShrunkSide, kShrunkSide); });
            // Red at half alpha over blue, blended in linear light; the black of the transparent texels is no part of it
            const Color half{188, 0, 187, 255};
            ExpectPixel(image, 9, 9, half);
            ExpectPixel(image, 12, 12, half);
        });
    }

    TEST(VulkanOffscreenPixelTest, ATriangleOfDrawGeometryFillsItsHalfOfTheSquare) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) {
            const Array<GeometryVertex, 3> vertices{{{0.0f, 4.0f, kGreen, 0.0f, 0.0f}, {40.0f, 4.0f, kGreen, 0.0f, 0.0f}, {0.0f, 44.0f, kGreen, 0.0f, 0.0f}}};
            const Array<int, 3> indices{0, 1, 2};
            const PixelBuffer image = CaptureFrame(backend, kBackground, [&] { backend.DrawGeometry(nullptr, vertices, indices, 8.0f, 0.0f); });
            ExpectPixel(image, 12, 10, kGreen);
            ExpectPixel(image, 40, 7, kGreen);
            ExpectPixel(image, 11, 36, kGreen);
            ExpectPixel(image, 40, 36, kBackground);  // beyond the long edge
            ExpectPixel(image, 4, 10, kBackground);   // left of the translation
        });
    }

    TEST(VulkanOffscreenPixelTest, AClipRectCutsTheDrawsInsideItOnly) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) {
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
        });
    }

    TEST(VulkanOffscreenPixelTest, EveryOneOfMoreFramesThanAreInFlightReadsBackItsOwnPicture) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) {
            constexpr int kFrames = VulkanRendererBackend::kMaxFramesInFlight * 2 + 1;
            // Frames nobody reads back follow each other with no wait for the last submit, only for the one that frees the slot
            for (int frame = 0; frame < kFrames; ++frame) {
                backend.BeginFrame(kOrange);
                backend.DrawFilledRect(0.0f, 0.0f, kWidth, kHeight, kGreen);
                backend.Present();
            }
            for (int frame = 0; frame < kFrames; ++frame) {
                SCOPED_TRACE(::testing::Message() << "frame " << frame);
                const Color clear{static_cast<uint8_t>(40 * frame), 20, 90, 255};
                const Color rect{10, static_cast<uint8_t>(250 - 40 * frame), 120, 255};
                const float x = 4.0f + 8.0f * static_cast<float>(frame);
                const PixelBuffer image = CaptureFrame(backend, clear, [&] { backend.DrawFilledRect(x, 8.0f, 6.0f, 6.0f, rect); });
                ExpectPixel(image, static_cast<uint32_t>(x) + 3, 11, rect);
                ExpectPixel(image, 32, 32, clear);
            }
        });
    }

    TEST(VulkanOffscreenPixelTest, ARenderTargetLeavesTheBackBufferToTheDrawsAfterIt) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) {
            constexpr uint32_t kTargetSize = 32;
            const IntrusivePtr<IRenderTarget> target = backend.CreateRenderTarget(kTargetSize, kTargetSize);
            ASSERT_TRUE(target);
            for (int frame = 0; frame <= VulkanRendererBackend::kMaxFramesInFlight; ++frame) {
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
        });
    }

    TEST(VulkanOffscreenPixelTest, ACaptureIsAnsweredOnceByAPresentOrWithAnError) {
        // Outside the body: a request that is still pending is answered by Destroy()
        int replaced = 0;
        int served = 0;
        int pending = 0;
        ForEachOffscreenBackend(kWidth, kHeight, [&](VulkanRendererBackend& backend) {
            replaced = served = pending = 0;
            const auto count = [](int& calls, bool wantImage) {
                return [&calls, wantImage](CaptureResult result) {
                    ++calls;
                    EXPECT_EQ(result.has_value(), wantImage);
                };
            };
            backend.RequestCapture(count(replaced, false));
            EXPECT_EQ(replaced, 0);
            backend.RequestCapture(count(served, true));
            EXPECT_EQ(replaced, 1);
            for (int frame = 0; frame < 2; ++frame) {
                backend.BeginFrame(kBackground);
                backend.Present();
                EXPECT_EQ(served, 1);
            }
            backend.RequestCapture(count(pending, false));
            EXPECT_EQ(pending, 0);
            backend.Destroy();
            EXPECT_EQ(pending, 1);
            // Without a window nor a device there is nothing to read
            backend.RequestCapture(count(pending, false));
            EXPECT_EQ(pending, 2);
            EXPECT_EQ(replaced, 1);
        });
    }

    TEST(VulkanOffscreenPixelTest, ABackendThatFailedToStartCanBeDestroyedAndStartedAgain) {
        ForEachAdapter([](uint32_t adapter) {
            const IntrusivePtr<VulkanRendererBackend> backend = New<VulkanRendererBackend>();
            // No pixels: it fails with the device made, and the validation layer reports what Destroy() leaves behind
            const std::expected<void, VulkanDeviceError> empty = backend->InitializeOffscreen(0, 0, adapter);
            EXPECT_TRUE(!empty && empty.error() == VulkanDeviceError::Failed);
            backend->Destroy();
            const std::expected<void, VulkanDeviceError> missing = backend->InitializeOffscreen(kWidth, kHeight, 1000);
            EXPECT_TRUE(!missing && missing.error() == VulkanDeviceError::Failed);
            backend->Destroy();
            backend->Destroy();

            ASSERT_TRUE(backend->InitializeOffscreen(kWidth, kHeight, adapter).has_value());
            ExpectPixel(CaptureFrame(*backend, kOrange, [] {}), 10, 10, kOrange);
            backend->Destroy();
        });
    }

}  // namespace BECore::Tests
