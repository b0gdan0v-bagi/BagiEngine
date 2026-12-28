#include <BECore/Renderer/ITexture.h>
#include <BECore/Renderer/MipChain.h>
#include <Common/Gpu2DCases.h>
#include <Common/GpuCaptureCases.h>
#include <CoreVulkan/Gpu/VulkanGpuDevice.h>
#include <CoreVulkan/VulkanRendererBackend.h>
#include <Vulkan/VulkanTestSupport.h>

namespace BECore::Tests {

    using namespace Gpu2D;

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
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) { ExpectARectToCoverItsPixelsFromTheTopLeftCorner(backend); });
    }

    TEST(VulkanOffscreenPixelTest, ATranslucentRectBlendsInLinearSpace) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) { ExpectATranslucentRectToBlendInLinearSpace(backend); });
    }

    TEST(VulkanOffscreenPixelTest, ATextureFromPixelsIsDrawnTheRightWayUpAndTinted) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) { ExpectATextureFromPixelsTheRightWayUpAndTinted(backend); });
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
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) { ExpectAShrunkTextureToShowTheAverageOfItsTexels(backend); });
    }

    TEST(VulkanOffscreenPixelTest, EveryLevelOfATextureShowsItsPicture) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) { ExpectEveryLevelToShowItsPictureAtTheWidthsIntelFails(backend); });
    }

    TEST(VulkanOffscreenPixelTest, AShrunkCheckerOfTransparentTexelsIsNotDarkened) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) { ExpectAShrunkCheckerOfTransparentTexelsNotToBeDarkened(backend); });
    }

    TEST(VulkanOffscreenPixelTest, ADataTextureIsSampledAsItsValues) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) { ExpectADataTextureToBeSampledAsItsValues(backend); });
    }

    TEST(VulkanOffscreenPixelTest, ATriangleOfDrawGeometryFillsItsHalfOfTheSquare) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) { ExpectATriangleOfDrawGeometryToFillItsHalfOfTheSquare(backend); });
    }

    TEST(VulkanOffscreenPixelTest, AClipRectCutsTheDrawsInsideItOnly) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) { ExpectAClipRectToCutTheDrawsInsideItOnly(backend); });
    }

    TEST(VulkanOffscreenPixelTest, EveryOneOfMoreFramesThanAreInFlightReadsBackItsOwnPicture) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) { ExpectEveryFrameToReadBackItsOwnPicture(backend, VulkanRendererBackend::kMaxFramesInFlight); });
    }

    TEST(VulkanOffscreenPixelTest, ARenderTargetLeavesTheBackBufferToTheDrawsAfterIt) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) { ExpectARenderTargetToLeaveTheBackBufferToTheDrawsAfterIt(backend, VulkanRendererBackend::kMaxFramesInFlight); });
    }

    TEST(VulkanOffscreenPixelTest, TheBlendModeOfA2DDrawCombinesItInLinearLight) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) { ExpectTheBlendModeOfADrawToCombineItInLinearLight(backend); });
    }

    TEST(VulkanOffscreenPixelTest, The2DDrawsAfterAPassOfTheDeviceKeepTheirBlendAndClip) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) { ExpectThe2DDrawsAfterAPassToKeepTheirBlendAndClip(backend, VulkanRendererBackend::kMaxFramesInFlight); });
    }

    TEST(VulkanOffscreenPixelTest, ARenderTargetAndTheBackBufferEachTakeThe2DDrawsInTheirOwnPixels) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) {
            ExpectATargetAndTheBackBufferToTakeTheDrawsInTheirOwnPixels(backend, VulkanRendererBackend::kMaxFramesInFlight, [&backend](IRenderTarget& target) { return ReadTarget(backend, target); });
        });
    }

    TEST(VulkanOffscreenPixelTest, BatchingChangesNoPixel) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) { ExpectBatchingToChangeNoPixel(backend); });
    }

    TEST(VulkanOffscreenPixelTest, ABatchIsOneDrawCallAndItsGeometryIsCountedOnce) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) {
            ExpectABatchToBeOneDrawCallWithItsGeometryCountedOnce(backend);
            // The 2D records into the pass the backend has open: the device has opened none of its own, which would have made a framebuffer
            EXPECT_EQ(static_cast<VulkanGpuDevice&>(*backend.GetGpuDevice()).GetResources().GetFramebuffers().GetCount(), 0u);
        });
    }

    TEST(VulkanOffscreenPixelTest, ABackendStartedAgainDrawsWithoutATextureAsBefore) {
        ForEachAdapter([](uint32_t adapter) {
            const IntrusivePtr<VulkanRendererBackend> backend = New<VulkanRendererBackend>();
            for (int start = 0; start < 2; ++start) {
                SCOPED_TRACE(::testing::Message() << "start " << start);
                ASSERT_TRUE(backend->InitializeOffscreen(kWidth, kHeight, adapter).has_value());
                const PixelBuffer image = CaptureFrame(*backend, kGrey, [&backend] { DrawRect(*backend, {0.0f, 0.0f, 16.0f, 16.0f}, kAdded, BlendMode::Add); });
                ExpectPixel(image, 8, 8, AddedOverGrey());
                backend->Destroy();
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

    // What a floating ImGui window samples before a frame has drawn into the target
    TEST(VulkanOffscreenPixelTest, ATargetNothingWroteIsOpaqueBlack) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) {
            const IntrusivePtr<IRenderTarget> target = backend.CreateRenderTarget(kWidth, kHeight);
            ASSERT_TRUE(target);
            const PixelBuffer image = ReadTarget(backend, *target);
            ExpectPixel(image, 0, 0, Color{0, 0, 0, 255});
            ExpectPixel(image, kWidth - 1, kHeight - 1, Color{0, 0, 0, 255});
        });
    }

    TEST(VulkanOffscreenPixelTest, ATargetCaptureHoldsTheTargetAtItsOwnSize) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) { GpuCapture::ExpectATargetCaptureToHoldTheTargetAtItsOwnSize(backend); });
    }

    TEST(VulkanOffscreenPixelTest, ATargetAndABackBufferRequestReplaceEachOther) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) { GpuCapture::ExpectATargetAndABackBufferRequestToReplaceEachOther(backend); });
    }

    TEST(VulkanOffscreenPixelTest, ATargetThatCannotBeReadIsAnError) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) { GpuCapture::ExpectATargetThatCannotBeReadToBeAnError(backend); });
    }

    TEST(VulkanOffscreenPixelTest, DestroyAnswersAPendingTargetCapture) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) { GpuCapture::ExpectDestroyToAnswerAPendingTargetCapture(backend); });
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
