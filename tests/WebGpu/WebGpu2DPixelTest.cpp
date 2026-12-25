#include <Common/Gpu2DCases.h>
#include <WebGpu/WebGpuTestSupport.h>

// The 2D draws of IRenderer on the WebGPU backend: the pictures of the other GPU backends

namespace BECore::Tests {

    using namespace Gpu2D;

    namespace {

        void With2DBackend(FunctionRef<void(WebGpuRendererBackend& backend)> body) {
            WithWebGpuBackend(kWidth, kHeight, body);
        }

    }  // namespace

    TEST(WebGpu2DPixelTest, ARectCoversItsPixelsFromTheTopLeftCorner) {
        With2DBackend([](WebGpuRendererBackend& backend) { ExpectARectToCoverItsPixelsFromTheTopLeftCorner(backend); });
    }

    TEST(WebGpu2DPixelTest, ATranslucentRectBlendsInLinearSpace) {
        With2DBackend([](WebGpuRendererBackend& backend) { ExpectATranslucentRectToBlendInLinearSpace(backend); });
    }

    TEST(WebGpu2DPixelTest, ATextureFromPixelsIsDrawnTheRightWayUpAndTinted) {
        With2DBackend([](WebGpuRendererBackend& backend) { ExpectATextureFromPixelsTheRightWayUpAndTinted(backend); });
    }

    TEST(WebGpu2DPixelTest, AShrunkTextureShowsTheAverageOfItsTexels) {
        With2DBackend([](WebGpuRendererBackend& backend) { ExpectAShrunkTextureToShowTheAverageOfItsTexels(backend); });
    }

    TEST(WebGpu2DPixelTest, EveryLevelOfATextureOfAnOddSizeShowsItsPicture) {
        With2DBackend([](WebGpuRendererBackend& backend) { ExpectEveryLevelOfTexturesOfOddSizesToShowItsPicture(backend); });
    }

    TEST(WebGpu2DPixelTest, AShrunkCheckerOfTransparentTexelsIsNotDarkened) {
        With2DBackend([](WebGpuRendererBackend& backend) { ExpectAShrunkCheckerOfTransparentTexelsNotToBeDarkened(backend); });
    }

    TEST(WebGpu2DPixelTest, ADataTextureIsSampledAsItsValues) {
        With2DBackend([](WebGpuRendererBackend& backend) { ExpectADataTextureToBeSampledAsItsValues(backend); });
    }

    TEST(WebGpu2DPixelTest, ATriangleOfDrawGeometryFillsItsHalfOfTheSquare) {
        With2DBackend([](WebGpuRendererBackend& backend) { ExpectATriangleOfDrawGeometryToFillItsHalfOfTheSquare(backend); });
    }

    TEST(WebGpu2DPixelTest, AClipRectCutsTheDrawsInsideItOnly) {
        With2DBackend([](WebGpuRendererBackend& backend) { ExpectAClipRectToCutTheDrawsInsideItOnly(backend); });
    }

    TEST(WebGpu2DPixelTest, EveryOneOfMoreFramesThanAreInFlightReadsBackItsOwnPicture) {
        With2DBackend([](WebGpuRendererBackend& backend) { ExpectEveryFrameToReadBackItsOwnPicture(backend, kWebGpuFramesInFlight); });
    }

    TEST(WebGpu2DPixelTest, ARenderTargetLeavesTheBackBufferToTheDrawsAfterIt) {
        With2DBackend([](WebGpuRendererBackend& backend) { ExpectARenderTargetToLeaveTheBackBufferToTheDrawsAfterIt(backend, kWebGpuFramesInFlight); });
    }

    TEST(WebGpu2DPixelTest, TheBlendModeOfA2DDrawCombinesItInLinearLight) {
        With2DBackend([](WebGpuRendererBackend& backend) { ExpectTheBlendModeOfADrawToCombineItInLinearLight(backend); });
    }

    TEST(WebGpu2DPixelTest, The2DDrawsAfterAPassOfTheDeviceKeepTheirBlendAndClip) {
        With2DBackend([](WebGpuRendererBackend& backend) { ExpectThe2DDrawsAfterAPassToKeepTheirBlendAndClip(backend, kWebGpuFramesInFlight); });
    }

    TEST(WebGpu2DPixelTest, ARenderTargetAndTheBackBufferEachTakeThe2DDrawsInTheirOwnPixels) {
        With2DBackend([](WebGpuRendererBackend& backend) {
            ExpectATargetAndTheBackBufferToTakeTheDrawsInTheirOwnPixels(backend, kWebGpuFramesInFlight, [&backend](IRenderTarget& target) { return ReadWebGpuTarget(backend, target); });
        });
    }

    TEST(WebGpu2DPixelTest, BatchingChangesNoPixel) {
        With2DBackend([](WebGpuRendererBackend& backend) { ExpectBatchingToChangeNoPixel(backend); });
    }

    TEST(WebGpu2DPixelTest, ABatchIsOneDrawCallAndItsGeometryIsCountedOnce) {
        With2DBackend([](WebGpuRendererBackend& backend) { ExpectABatchToBeOneDrawCallWithItsGeometryCountedOnce(backend); });
    }

    TEST(WebGpu2DPixelTest, ADrawThatCannotReachTheOutputIsNeitherDrawnNorCounted) {
        With2DBackend([](WebGpuRendererBackend& backend) {
            const Array<uint8_t, kPixelChannels> pixel{255, 255, 255, 255};
            const IntrusivePtr<ITexture> stale = backend.CreateTexture(pixel.data(), 1, 1);
            ASSERT_TRUE(stale);
            backend.Destroy();
            ASSERT_TRUE(backend.InitializeOffscreen(kWidth, kHeight));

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

    // The painter of the first start keeps a pipeline and a white texture, whose objects mean nothing after the restart
    TEST(WebGpu2DPixelTest, ABackendStartedAgainDrawsWithoutATextureAsBefore) {
        With2DBackend([](WebGpuRendererBackend& backend) {
            for (int start = 0; start < 2; ++start) {
                SCOPED_TRACE(::testing::Message() << "start " << start);
                const PixelBuffer image = CaptureFrame(backend, kGrey, [&backend] { DrawRect(backend, {0.0f, 0.0f, 16.0f, 16.0f}, kAdded, BlendMode::Add); });
                ExpectPixel(image, 8, 8, AddedOverGrey());
                // In the middle of a frame, with the 2D output started and a batch waiting
                backend.BeginFrame(kGrey);
                backend.DrawFilledRect(0.0f, 0.0f, 8.0f, 8.0f, kOrange);
                backend.Flush();
                backend.DrawFilledRect(8.0f, 0.0f, 8.0f, 8.0f, kOrange);
                backend.Destroy();
                ASSERT_TRUE(backend.InitializeOffscreen(kWidth, kHeight));
            }
        });
    }

}  // namespace BECore::Tests
