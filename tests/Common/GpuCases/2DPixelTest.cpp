#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/ITexture.h>
#include <Common/Gpu2DCases.h>
#include <Common/GpuCases/GpuTestBackend.h>

// The 2D draws of IRenderer: the pictures every GPU backend must give

namespace BECore::Tests {

    using namespace Gpu2D;

    namespace {

        void ForEach2DBackend(FunctionRef<void(IRenderer&)> body) {
            GpuBackend::ForEach(kWidth, kHeight, body);
        }

    }  // namespace

    TEST(BE_GPU_SUITE(2DPixelTest), ARectCoversItsPixelsFromTheTopLeftCorner) {
        ForEach2DBackend([](IRenderer& backend) { ExpectARectToCoverItsPixelsFromTheTopLeftCorner(backend); });
    }

    TEST(BE_GPU_SUITE(2DPixelTest), ATranslucentRectBlendsInLinearSpace) {
        ForEach2DBackend([](IRenderer& backend) { ExpectATranslucentRectToBlendInLinearSpace(backend); });
    }

    TEST(BE_GPU_SUITE(2DPixelTest), ATextureFromPixelsIsDrawnTheRightWayUpAndTinted) {
        ForEach2DBackend([](IRenderer& backend) { ExpectATextureFromPixelsTheRightWayUpAndTinted(backend); });
    }

    TEST(BE_GPU_SUITE(2DPixelTest), AShrunkTextureShowsTheAverageOfItsTexels) {
        ForEach2DBackend([](IRenderer& backend) { ExpectAShrunkTextureToShowTheAverageOfItsTexels(backend); });
    }

    TEST(BE_GPU_SUITE(2DPixelTest), EveryLevelOfATextureShowsItsPicture) {
        ForEach2DBackend([](IRenderer& backend) { ExpectEveryLevelToShowItsPictureAtTheWidthsIntelFails(backend); });
    }

    TEST(BE_GPU_SUITE(2DPixelTest), AShrunkCheckerOfTransparentTexelsIsNotDarkened) {
        ForEach2DBackend([](IRenderer& backend) { ExpectAShrunkCheckerOfTransparentTexelsNotToBeDarkened(backend); });
    }

    TEST(BE_GPU_SUITE(2DPixelTest), ADataTextureIsSampledAsItsValues) {
        ForEach2DBackend([](IRenderer& backend) { ExpectADataTextureToBeSampledAsItsValues(backend); });
    }

    TEST(BE_GPU_SUITE(2DPixelTest), ATriangleOfDrawGeometryFillsItsHalfOfTheSquare) {
        ForEach2DBackend([](IRenderer& backend) { ExpectATriangleOfDrawGeometryToFillItsHalfOfTheSquare(backend); });
    }

    TEST(BE_GPU_SUITE(2DPixelTest), AClipRectCutsTheDrawsInsideItOnly) {
        ForEach2DBackend([](IRenderer& backend) { ExpectAClipRectToCutTheDrawsInsideItOnly(backend); });
    }

    TEST(BE_GPU_SUITE(2DPixelTest), EveryOneOfMoreFramesThanAreInFlightReadsBackItsOwnPicture) {
        ForEach2DBackend([](IRenderer& backend) { ExpectEveryFrameToReadBackItsOwnPicture(backend, GpuBackend::FramesInFlight()); });
    }

    TEST(BE_GPU_SUITE(2DPixelTest), ARenderTargetLeavesTheBackBufferToTheDrawsAfterIt) {
        ForEach2DBackend([](IRenderer& backend) { ExpectARenderTargetToLeaveTheBackBufferToTheDrawsAfterIt(backend, GpuBackend::FramesInFlight()); });
    }

    TEST(BE_GPU_SUITE(2DPixelTest), TheBlendModeOfA2DDrawCombinesItInLinearLight) {
        ForEach2DBackend([](IRenderer& backend) { ExpectTheBlendModeOfADrawToCombineItInLinearLight(backend); });
    }

    TEST(BE_GPU_SUITE(2DPixelTest), The2DDrawsAfterAPassOfTheDeviceKeepTheirBlendAndClip) {
        ForEach2DBackend([](IRenderer& backend) { ExpectThe2DDrawsAfterAPassToKeepTheirBlendAndClip(backend, GpuBackend::FramesInFlight()); });
    }

    TEST(BE_GPU_SUITE(2DPixelTest), ARenderTargetAndTheBackBufferEachTakeThe2DDrawsInTheirOwnPixels) {
        ForEach2DBackend([](IRenderer& backend) {
            ExpectATargetAndTheBackBufferToTakeTheDrawsInTheirOwnPixels(backend, GpuBackend::FramesInFlight(), [&backend](IRenderTarget& target) { return GpuBackend::ReadTarget(backend, target); });
        });
    }

    TEST(BE_GPU_SUITE(2DPixelTest), BatchingChangesNoPixel) {
        ForEach2DBackend([](IRenderer& backend) { ExpectBatchingToChangeNoPixel(backend); });
    }

    TEST(BE_GPU_SUITE(2DPixelTest), ABatchIsOneDrawCallAndItsGeometryIsCountedOnce) {
        ForEach2DBackend([](IRenderer& backend) { ExpectABatchToBeOneDrawCallWithItsGeometryCountedOnce(backend); });
    }

    TEST(BE_GPU_SUITE(2DPixelTest), ADrawThatCannotReachTheOutputIsNeitherDrawnNorCounted) {
        GpuBackend::ForEachRestartable(kWidth, kHeight, [](IRenderer& backend, FunctionRef<bool()> start) {
            const Array<uint8_t, kPixelChannels> pixel{255, 255, 255, 255};
            const IntrusivePtr<ITexture> stale = backend.CreateTexture(pixel.data(), 1, 1);
            ASSERT_TRUE(stale);
            backend.Destroy();
            ASSERT_TRUE(start());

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

    // What the first start keeps for the draws without a texture (a pipeline, a white texture) means nothing after the restart
    TEST(BE_GPU_SUITE(2DPixelTest), ABackendStartedAgainDrawsWithoutATextureAsBefore) {
        GpuBackend::ForEachRestartable(kWidth, kHeight, [](IRenderer& backend, FunctionRef<bool()> start) {
            for (int run = 0; run < 2; ++run) {
                SCOPED_TRACE(::testing::Message() << "start " << run);
                const PixelBuffer image = CaptureFrame(backend, kGrey, [&backend] { DrawRect(backend, {0.0f, 0.0f, 16.0f, 16.0f}, kAdded, BlendMode::Add); });
                ExpectPixel(image, 8, 8, AddedOverGrey());
                // In the middle of a frame, with the 2D output started and a batch waiting
                backend.BeginFrame(kGrey);
                backend.DrawFilledRect(0.0f, 0.0f, 8.0f, 8.0f, kOrange);
                backend.Flush();
                backend.DrawFilledRect(8.0f, 0.0f, 8.0f, 8.0f, kOrange);
                backend.Destroy();
                ASSERT_TRUE(start());
            }
        });
    }

    // A widget may make its target at its first draw, in the middle of a frame: what is drawn after it keeps the clip
    TEST(BE_GPU_SUITE(2DPixelTest), ATargetMadeBetweenClippedDrawsLeavesTheirClip) {
        ForEach2DBackend([](IRenderer& backend) {
            IntrusivePtr<IRenderTarget> target;
            const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
                backend.PushClipRect(Rect{16.0f, 8.0f, 16.0f, 16.0f});
                backend.DrawFilledRect(0.0f, 0.0f, kWidth, kHeight, kOrange);
                backend.Flush();
                target = backend.CreateRenderTarget(kTargetWidth, kTargetHeight);
                backend.DrawFilledRect(0.0f, 0.0f, kWidth, kHeight, kGreen);
                backend.PopClipRect();
            });
            ASSERT_TRUE(target);
            ExpectPixel(image, 24, 16, kGreen);
            ExpectPixel(image, 4, 4, kBackground);
            ExpectPixel(image, 40, 16, kBackground);
        });
    }

    // What a floating ImGui window samples before a frame has drawn into the target
    TEST(BE_GPU_SUITE(2DPixelTest), ATargetNothingWroteIsOpaqueBlack) {
        ForEach2DBackend([](IRenderer& backend) {
            const IntrusivePtr<IRenderTarget> target = backend.CreateRenderTarget(kTargetWidth, kTargetHeight);
            ASSERT_TRUE(target);
            const PixelBuffer image = GpuBackend::ReadTarget(backend, *target);
            const Color black{0, 0, 0, 255};
            ExpectPixel(image, 0, 0, black);
            ExpectPixel(image, kTargetWidth - 1, kTargetHeight - 1, black);
        });
    }

}  // namespace BECore::Tests
