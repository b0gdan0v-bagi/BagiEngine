#include <Common/GpuDepthOfFieldCases.h>
#include <SdlGpu/SdlGpuTestSupport.h>

namespace BECore::Tests {

    namespace {

        void ForEachDepthOfFieldBackend(FunctionRef<void(SdlGpuRendererBackend&)> body) {
            ForEachSdlGpuBackend(GpuDepthOfField::kWidth, GpuDepthOfField::kHeight, [&body](SdlGpuRendererBackend& backend, SdlGpuDriver) { body(backend); });
        }

    }  // namespace

    TEST(SdlGpuDepthOfFieldPixelTest, WhatIsInFocusStaysSharpBeforeABlurredBackground) {
        ForEachDepthOfFieldBackend([](SdlGpuRendererBackend& backend) { GpuDepthOfField::ExpectWhatIsInFocusToStaySharpBeforeABlurredBackground(backend); });
    }

    TEST(SdlGpuDepthOfFieldPixelTest, ASharpObjectHasNoHalo) {
        ForEachDepthOfFieldBackend([](SdlGpuRendererBackend& backend) { GpuDepthOfField::ExpectNoHaloAroundASharpObject(backend); });
    }

    TEST(SdlGpuDepthOfFieldPixelTest, WhatIsBeforeTheFocusSpreadsPastItsSilhouette) {
        ForEachDepthOfFieldBackend([](SdlGpuRendererBackend& backend) { GpuDepthOfField::ExpectWhatIsBeforeTheFocusToSpreadPastItsSilhouette(backend); });
    }

    TEST(SdlGpuDepthOfFieldPixelTest, TheLargestBlurBoundsTheReach) {
        ForEachDepthOfFieldBackend([](SdlGpuRendererBackend& backend) { GpuDepthOfField::ExpectTheLargestBlurToBoundTheReach(backend); });
    }

    TEST(SdlGpuDepthOfFieldPixelTest, ALargerApertureBlursMore) {
        ForEachDepthOfFieldBackend([](SdlGpuRendererBackend& backend) { GpuDepthOfField::ExpectALargerApertureToBlurMore(backend); });
    }

    TEST(SdlGpuDepthOfFieldPixelTest, TheFocusDistanceMovesWhatIsSharp) {
        ForEachDepthOfFieldBackend([](SdlGpuRendererBackend& backend) { GpuDepthOfField::ExpectTheFocusDistanceToMoveWhatIsSharp(backend); });
    }

    TEST(SdlGpuDepthOfFieldPixelTest, WhereNothingIsIsBlurredAsEndlesslyFar) {
        ForEachDepthOfFieldBackend([](SdlGpuRendererBackend& backend) { GpuDepthOfField::ExpectWhereNothingIsToBeBlurredAsEndlesslyFar(backend); });
    }

    TEST(SdlGpuDepthOfFieldPixelTest, TurnedOffItLeavesThePictureAsItWas) {
        ForEachDepthOfFieldBackend([](SdlGpuRendererBackend& backend) { GpuDepthOfField::ExpectTheEffectTurnedOffToLeaveThePictureAsItWas(backend); });
    }

    TEST(SdlGpuDepthOfFieldPixelTest, TheBloomFollowsTheBlurredPicture) {
        ForEachDepthOfFieldBackend([](SdlGpuRendererBackend& backend) { GpuDepthOfField::ExpectTheBloomToFollowTheBlurredPicture(backend); });
    }

    TEST(SdlGpuDepthOfFieldPixelTest, AScaledAndAResizedPictureBlurAsTheWholeOne) {
        ForEachDepthOfFieldBackend([](SdlGpuRendererBackend& backend) { GpuDepthOfField::ExpectAScaledAndAResizedPictureToBlurAsTheWholeOne(backend); });
    }

}  // namespace BECore::Tests
