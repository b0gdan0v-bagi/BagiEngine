#include <Common/Gpu2DCases.h>
#include <WebGl/WebGlTestSupport.h>

// The 2D draws of IRenderer on the WebGL backend: the pictures of the other GPU backends

namespace BECore::Tests {

    using namespace Gpu2D;

    namespace {

        void With2DBackend(FunctionRef<void(WebGlRendererBackend& backend)> body) {
            WithWebGlBackend(kWidth, kHeight, body);
        }

    }  // namespace

    TEST(WebGl2DPixelTest, ARectCoversItsPixelsFromTheTopLeftCorner) {
        With2DBackend([](WebGlRendererBackend& backend) { ExpectARectToCoverItsPixelsFromTheTopLeftCorner(backend); });
    }

    TEST(WebGl2DPixelTest, ATranslucentRectBlendsInLinearSpace) {
        With2DBackend([](WebGlRendererBackend& backend) { ExpectATranslucentRectToBlendInLinearSpace(backend); });
    }

    TEST(WebGl2DPixelTest, ATextureFromPixelsIsDrawnTheRightWayUpAndTinted) {
        With2DBackend([](WebGlRendererBackend& backend) { ExpectATextureFromPixelsTheRightWayUpAndTinted(backend); });
    }

    TEST(WebGl2DPixelTest, AShrunkTextureShowsTheAverageOfItsTexels) {
        With2DBackend([](WebGlRendererBackend& backend) { ExpectAShrunkTextureToShowTheAverageOfItsTexels(backend); });
    }

    TEST(WebGl2DPixelTest, EveryLevelOfATextureOfAnOddSizeShowsItsPicture) {
        With2DBackend([](WebGlRendererBackend& backend) { ExpectEveryLevelOfTexturesOfOddSizesToShowItsPicture(backend); });
    }

    TEST(WebGl2DPixelTest, AShrunkCheckerOfTransparentTexelsIsNotDarkened) {
        With2DBackend([](WebGlRendererBackend& backend) { ExpectAShrunkCheckerOfTransparentTexelsNotToBeDarkened(backend); });
    }

    TEST(WebGl2DPixelTest, ADataTextureIsSampledAsItsValues) {
        With2DBackend([](WebGlRendererBackend& backend) { ExpectADataTextureToBeSampledAsItsValues(backend); });
    }

    TEST(WebGl2DPixelTest, ATriangleOfDrawGeometryFillsItsHalfOfTheSquare) {
        With2DBackend([](WebGlRendererBackend& backend) { ExpectATriangleOfDrawGeometryToFillItsHalfOfTheSquare(backend); });
    }

    TEST(WebGl2DPixelTest, AClipRectCutsTheDrawsInsideItOnly) {
        With2DBackend([](WebGlRendererBackend& backend) { ExpectAClipRectToCutTheDrawsInsideItOnly(backend); });
    }

    TEST(WebGl2DPixelTest, EveryOneOfMoreFramesThanAreInFlightReadsBackItsOwnPicture) {
        With2DBackend([](WebGlRendererBackend& backend) { ExpectEveryFrameToReadBackItsOwnPicture(backend, kWebGlFramesInFlight); });
    }

    TEST(WebGl2DPixelTest, ARenderTargetLeavesTheBackBufferToTheDrawsAfterIt) {
        With2DBackend([](WebGlRendererBackend& backend) { ExpectARenderTargetToLeaveTheBackBufferToTheDrawsAfterIt(backend, kWebGlFramesInFlight); });
    }

    TEST(WebGl2DPixelTest, TheBlendModeOfA2DDrawCombinesItInLinearLight) {
        With2DBackend([](WebGlRendererBackend& backend) { ExpectTheBlendModeOfADrawToCombineItInLinearLight(backend); });
    }

    TEST(WebGl2DPixelTest, The2DDrawsAfterAPassOfTheDeviceKeepTheirBlendAndClip) {
        With2DBackend([](WebGlRendererBackend& backend) { ExpectThe2DDrawsAfterAPassToKeepTheirBlendAndClip(backend, kWebGlFramesInFlight); });
    }

    TEST(WebGl2DPixelTest, ARenderTargetAndTheBackBufferEachTakeThe2DDrawsInTheirOwnPixels) {
        With2DBackend([](WebGlRendererBackend& backend) {
            ExpectATargetAndTheBackBufferToTakeTheDrawsInTheirOwnPixels(backend, kWebGlFramesInFlight, [](IRenderTarget& target) { return ReadWebGlTarget(target); });
        });
    }

    TEST(WebGl2DPixelTest, BatchingChangesNoPixel) {
        With2DBackend([](WebGlRendererBackend& backend) { ExpectBatchingToChangeNoPixel(backend); });
    }

    TEST(WebGl2DPixelTest, ABatchIsOneDrawCallAndItsGeometryIsCountedOnce) {
        With2DBackend([](WebGlRendererBackend& backend) { ExpectABatchToBeOneDrawCallWithItsGeometryCountedOnce(backend); });
    }

    TEST(WebGl2DPixelTest, ADrawThatCannotReachTheOutputIsNeitherDrawnNorCounted) {
        With2DBackend([](WebGlRendererBackend& backend) {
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

    // The painter of the first start keeps a pipeline and a white texture, whose GL names mean nothing after the restart
    TEST(WebGl2DPixelTest, ABackendStartedAgainDrawsWithoutATextureAsBefore) {
        With2DBackend([](WebGlRendererBackend& backend) {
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
