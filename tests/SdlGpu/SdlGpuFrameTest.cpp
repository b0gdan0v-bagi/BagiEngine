#include <BECore/RefCounted/New.h>
#include <SDL3/SDL_video.h>
#include <SdlGpu/SdlGpuTestSupport.h>

namespace BECore::Tests {

    namespace {

        // Not square, so that a swapped width and height shows
        constexpr uint32_t kWidth = 64;
        constexpr uint32_t kHeight = 48;
        const Color kBackground{40, 90, 200, 255};

        void ExpectFrameOfColour(const PixelBuffer& image, uint32_t width, uint32_t height, const Color& colour) {
            EXPECT_EQ(image.width, width);
            EXPECT_EQ(image.height, height);
            EXPECT_EQ(image.rgba.size(), size_t{width} * height * kPixelChannels);
            ExpectPixel(image, 0, 0, colour);
            ExpectPixel(image, width - 1, height - 1, colour);
        }

        // Asks for a capture whose answer goes to @p answer. True when it came at once
        bool AskForCapture(SdlGpuRendererBackend& backend, Optional<CaptureResult>& answer) {
            backend.RequestCapture([&answer](CaptureResult result) { answer = std::move(result); });
            return answer.has_value();
        }

    }  // namespace

    TEST(SdlGpuFrameTest, AnEmptyFrameIsTheColourOfBeginFrameAtTheSizeAskedFor) {
        ForEachSdlGpuBackend(kWidth, kHeight, [](SdlGpuRendererBackend& backend, SdlGpuDriver driver) {
            EXPECT_STREQ(backend.GetDriverName(), SdlGpuRendererBackend::DriverName(driver));
            EXPECT_EQ(backend.GetOutputWidth(), static_cast<float>(kWidth));
            EXPECT_EQ(backend.GetOutputHeight(), static_cast<float>(kHeight));
            ExpectFrameOfColour(CaptureFrame(backend, kBackground, [] {}), kWidth, kHeight, kBackground);
        });
    }

    TEST(SdlGpuFrameTest, AnOffscreenBackendLetsTheDisplaySleep) {
        ForEachSdlGpuBackend(kWidth, kHeight, [](SdlGpuRendererBackend&, SdlGpuDriver) { EXPECT_TRUE(SDL_ScreenSaverEnabled()); });
    }

    TEST(SdlGpuFrameTest, MoreFramesThanAreInFlightEachHaveTheirOwnColour) {
        ForEachSdlGpuBackend(kWidth, kHeight, [](SdlGpuRendererBackend& backend, SdlGpuDriver) {
            constexpr uint32_t kRounds = SdlGpuRendererBackend::kMaxFramesInFlight + 1;
            constexpr uint8_t kStep = 60;
            for (uint32_t round = 0; round < kRounds; ++round) {
                // Frames nobody reads, so that the next one finds every slot busy
                for (uint32_t frame = 0; frame < SdlGpuRendererBackend::kMaxFramesInFlight; ++frame) {
                    backend.BeginFrame(Color{255, 255, 255, 255});
                    backend.Present();
                }
                const Color colour{static_cast<uint8_t>(round * kStep), static_cast<uint8_t>(255 - round * kStep), 30, 255};
                ExpectFrameOfColour(CaptureFrame(backend, colour, [] {}), kWidth, kHeight, colour);
            }
        });
    }

    // The first set of a buffer is copied at once and the later ones together, so a batch that still waits has to reach its buffer also when that
    // buffer is outgrown before the copy
    TEST(SdlGpuFrameTest, EveryBatchOfAFrameIsDrawnWhenTheGeometryOutgrowsItsBuffersBetweenThem) {
        ForEachSdlGpuBackend(kWidth, kHeight, [](SdlGpuRendererBackend& backend, SdlGpuDriver) {
            // One batch of this many quads outgrows the first vertex buffer of a frame, and two the first index buffer
            constexpr uint32_t kBigBatch = 8000;
            constexpr uint32_t kSide = 16;
            // The first frame grows the buffers; the next ones fill them as they are, in other colours
            for (uint8_t frame = 0; frame < 3; ++frame) {
                const auto shade = static_cast<uint8_t>(frame * 80);
                struct Batch {
                    uint32_t column;
                    uint32_t row;
                    uint32_t quads;
                    Color colour;
                };
                const Array<Batch, 5> batches{{{0, 0, 1, {255, shade, 0, 255}},
                                               {1, 0, 1, {0, 255, shade, 255}},
                                               {2, 0, kBigBatch, {shade, 0, 255, 255}},
                                               {3, 0, kBigBatch, {255, 255, shade, 255}},
                                               {0, 1, 1, {shade, 255, 255, 255}}}};
                const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
                    for (const Batch& batch : batches) {
                        for (uint32_t quad = 0; quad < batch.quads; ++quad) {
                            backend.DrawFilledRect(static_cast<float>(batch.column * kSide), static_cast<float>(batch.row * kSide), kSide, kSide, batch.colour);
                        }
                        backend.Flush();
                    }
                });
                for (const Batch& batch : batches) {
                    ExpectPixel(image, batch.column * kSide + kSide / 2, batch.row * kSide + kSide / 2, batch.colour);
                }
            }
        });
    }

    TEST(SdlGpuFrameTest, ACaptureWithoutAStartedBackendAnswersAnError) {
        ForEachSdlGpuBackend(kWidth, kHeight, [](SdlGpuRendererBackend& started, SdlGpuDriver) {
            const IntrusivePtr<SdlGpuRendererBackend> fresh = New<SdlGpuRendererBackend>();
            Optional<CaptureResult> before;
            ASSERT_TRUE(AskForCapture(*fresh, before));
            EXPECT_FALSE(before->has_value());

            started.Destroy();
            Optional<CaptureResult> after;
            ASSERT_TRUE(AskForCapture(started, after));
            EXPECT_FALSE(after->has_value());
        });
    }

    TEST(SdlGpuFrameTest, ANewerCaptureRequestAnswersThePendingOneWithAnError) {
        ForEachSdlGpuBackend(kWidth, kHeight, [](SdlGpuRendererBackend& backend, SdlGpuDriver) {
            Optional<CaptureResult> replaced;
            EXPECT_FALSE(AskForCapture(backend, replaced));
            const PixelBuffer image = CaptureFrame(backend, kBackground, [] {});
            ASSERT_TRUE(replaced);
            EXPECT_FALSE(replaced->has_value());
            ExpectPixel(image, 0, 0, kBackground);
        });
    }

    TEST(SdlGpuFrameTest, ABackendDestroyedInTheMiddleOfAFrameStartsAgain) {
        ForEachSdlGpuBackend(kWidth, kHeight, [](SdlGpuRendererBackend& backend, SdlGpuDriver driver) {
            CaptureFrame(backend, kBackground, [] {});
            backend.BeginFrame(kBackground);
            Optional<CaptureResult> pending;
            EXPECT_FALSE(AskForCapture(backend, pending));
            // The frame dies with its geometry copied and not submitted
            backend.DrawFilledRect(0.0f, 0.0f, 8.0f, 8.0f, kBackground);
            backend.Flush();
            backend.Destroy();
            ASSERT_TRUE(pending);
            EXPECT_FALSE(pending->has_value());
            EXPECT_EQ(backend.GetOutputWidth(), 0.0f);

            // Calls a stopped backend must take without reaching SDL, whose checks would abort
            backend.BeginFrame(kBackground);
            backend.Present();
            backend.WaitIdle();
            backend.Destroy();

            constexpr uint32_t kOtherWidth = 32;
            constexpr uint32_t kOtherHeight = 40;
            const Color colour{200, 60, 20, 255};
            ASSERT_TRUE(backend.InitializeOffscreen(kOtherWidth, kOtherHeight, driver));
            backend.Present();  // no frame is open
            backend.BeginFrame(kBackground);
            // The second BeginFrame() keeps the frame and names its colour
            ExpectFrameOfColour(CaptureFrame(backend, colour, [] {}), kOtherWidth, kOtherHeight, colour);
        });
    }

}  // namespace BECore::Tests
