#include <BECore/RefCounted/New.h>
#include <BECore/Renderer/ITexture.h>
#include <Common/Gpu2DCases.h>
#include <SdlGpu/SdlGpuTestSupport.h>

namespace BECore::Tests {

    using namespace Gpu2D;

    namespace {

        void ForEach2DBackend(FunctionRef<void(SdlGpuRendererBackend&)> body) {
            ForEachSdlGpuBackend(kWidth, kHeight, [&body](SdlGpuRendererBackend& backend, SdlGpuDriver) { body(backend); });
        }

    }  // namespace

    TEST(SdlGpu2DPixelTest, ARectCoversItsPixelsFromTheTopLeftCorner) {
        ForEach2DBackend([](SdlGpuRendererBackend& backend) { ExpectARectToCoverItsPixelsFromTheTopLeftCorner(backend); });
    }

    TEST(SdlGpu2DPixelTest, ATranslucentRectBlendsInLinearSpace) {
        ForEach2DBackend([](SdlGpuRendererBackend& backend) { ExpectATranslucentRectToBlendInLinearSpace(backend); });
    }

    TEST(SdlGpu2DPixelTest, ATextureFromPixelsIsDrawnTheRightWayUpAndTinted) {
        ForEach2DBackend([](SdlGpuRendererBackend& backend) { ExpectATextureFromPixelsTheRightWayUpAndTinted(backend); });
    }

    TEST(SdlGpu2DPixelTest, AShrunkTextureShowsTheAverageOfItsTexels) {
        ForEach2DBackend([](SdlGpuRendererBackend& backend) { ExpectAShrunkTextureToShowTheAverageOfItsTexels(backend); });
    }

    TEST(SdlGpu2DPixelTest, EveryLevelOfATextureOfAnOddSizeShowsItsPicture) {
        ForEach2DBackend([](SdlGpuRendererBackend& backend) { ExpectEveryLevelOfTexturesOfOddSizesToShowItsPicture(backend); });
    }

    TEST(SdlGpu2DPixelTest, AShrunkCheckerOfTransparentTexelsIsNotDarkened) {
        ForEach2DBackend([](SdlGpuRendererBackend& backend) { ExpectAShrunkCheckerOfTransparentTexelsNotToBeDarkened(backend); });
    }

    TEST(SdlGpu2DPixelTest, ADataTextureIsSampledAsItsValues) {
        ForEach2DBackend([](SdlGpuRendererBackend& backend) { ExpectADataTextureToBeSampledAsItsValues(backend); });
    }

    TEST(SdlGpu2DPixelTest, ATriangleOfDrawGeometryFillsItsHalfOfTheSquare) {
        ForEach2DBackend([](SdlGpuRendererBackend& backend) { ExpectATriangleOfDrawGeometryToFillItsHalfOfTheSquare(backend); });
    }

    TEST(SdlGpu2DPixelTest, AClipRectCutsTheDrawsInsideItOnly) {
        ForEach2DBackend([](SdlGpuRendererBackend& backend) { ExpectAClipRectToCutTheDrawsInsideItOnly(backend); });
    }

    TEST(SdlGpu2DPixelTest, EveryOneOfMoreFramesThanAreInFlightReadsBackItsOwnPicture) {
        ForEach2DBackend([](SdlGpuRendererBackend& backend) { ExpectEveryFrameToReadBackItsOwnPicture(backend, SdlGpuRendererBackend::kMaxFramesInFlight); });
    }

    TEST(SdlGpu2DPixelTest, ARenderTargetLeavesTheBackBufferToTheDrawsAfterIt) {
        ForEach2DBackend([](SdlGpuRendererBackend& backend) { ExpectARenderTargetToLeaveTheBackBufferToTheDrawsAfterIt(backend, SdlGpuRendererBackend::kMaxFramesInFlight); });
    }

    TEST(SdlGpu2DPixelTest, TheBlendModeOfA2DDrawCombinesItInLinearLight) {
        ForEach2DBackend([](SdlGpuRendererBackend& backend) { ExpectTheBlendModeOfADrawToCombineItInLinearLight(backend); });
    }

    TEST(SdlGpu2DPixelTest, The2DDrawsAfterAPassOfTheDeviceKeepTheirBlendAndClip) {
        ForEach2DBackend([](SdlGpuRendererBackend& backend) { ExpectThe2DDrawsAfterAPassToKeepTheirBlendAndClip(backend, SdlGpuRendererBackend::kMaxFramesInFlight); });
    }

    TEST(SdlGpu2DPixelTest, ARenderTargetAndTheBackBufferEachTakeThe2DDrawsInTheirOwnPixels) {
        ForEach2DBackend([](SdlGpuRendererBackend& backend) {
            ExpectATargetAndTheBackBufferToTakeTheDrawsInTheirOwnPixels(backend, SdlGpuRendererBackend::kMaxFramesInFlight,
                                                                        [&backend](IRenderTarget& target) { return ReadSdlGpuTarget(backend, target); });
        });
    }

    TEST(SdlGpu2DPixelTest, BatchingChangesNoPixel) {
        ForEach2DBackend([](SdlGpuRendererBackend& backend) { ExpectBatchingToChangeNoPixel(backend); });
    }

    TEST(SdlGpu2DPixelTest, ABatchIsOneDrawCallAndItsGeometryIsCountedOnce) {
        ForEach2DBackend([](SdlGpuRendererBackend& backend) { ExpectABatchToBeOneDrawCallWithItsGeometryCountedOnce(backend); });
    }

    TEST(SdlGpu2DPixelTest, ADrawThatCannotReachTheOutputIsNeitherDrawnNorCounted) {
        ForEachSdlGpuBackend(kWidth, kHeight, [](SdlGpuRendererBackend& backend, SdlGpuDriver driver) {
            const Array<uint8_t, kPixelChannels> pixel{255, 255, 255, 255};
            const IntrusivePtr<ITexture> stale = backend.CreateTexture(pixel.data(), 1, 1);
            ASSERT_TRUE(stale);
            backend.Destroy();
            ASSERT_TRUE(backend.InitializeOffscreen(kWidth, kHeight, driver).has_value());

            backend.TakeRenderCounters();
            backend.DrawFilledRect(0.0f, 0.0f, kWidth, kHeight, kOrange);  // no frame is open
            const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
                // A texture of an earlier start
                backend.DrawTexture(*stale, nullptr, 0.0f, 0.0f, kWidth, kHeight);
                backend.PushClipRect(Rect{2.0f * kWidth, 0.0f, 8.0f, 8.0f});
                backend.DrawFilledRect(0.0f, 0.0f, kWidth, kHeight, kOrange);
                backend.PopClipRect();
            });
            ExpectPixel(image, kWidth / 2, kHeight / 2, kBackground);
            EXPECT_EQ(backend.TakeRenderCounters().primitives, 0u);
        });
    }

    TEST(SdlGpu2DPixelTest, ABackendStartedAgainDrawsWithoutATextureAsBefore) {
        ForEachSdlGpuBackend(kWidth, kHeight, [](SdlGpuRendererBackend& backend, SdlGpuDriver driver) {
            for (int start = 0; start < 2; ++start) {
                SCOPED_TRACE(::testing::Message() << "start " << start);
                const PixelBuffer image = CaptureFrame(backend, kGrey, [&backend] { DrawRect(backend, {0.0f, 0.0f, 16.0f, 16.0f}, kAdded, BlendMode::Add); });
                ExpectPixel(image, 8, 8, AddedOverGrey());
                // In the middle of a frame, with the 2D pass open and a batch waiting
                backend.BeginFrame(kGrey);
                backend.DrawFilledRect(0.0f, 0.0f, 8.0f, 8.0f, kOrange);
                backend.Flush();
                backend.DrawFilledRect(8.0f, 0.0f, 8.0f, 8.0f, kOrange);
                backend.Destroy();
                ASSERT_TRUE(backend.InitializeOffscreen(kWidth, kHeight, driver).has_value());
            }
        });
    }

}  // namespace BECore::Tests
