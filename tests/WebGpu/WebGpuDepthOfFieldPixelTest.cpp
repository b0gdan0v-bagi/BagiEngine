#include <Common/GpuDepthOfFieldCases.h>
#include <WebGpu/WebGpuTestSupport.h>

// The depth of field of the post chain on the WebGPU backend. The cases need no shader of their own: the shaders of the effect, of the bloom and
// the tonemap come cooked from the desktop build, as for GpuHdr's tonemap cases

namespace BECore::Tests {

    namespace {

        void WithDepthOfFieldBackend(FunctionRef<void(WebGpuRendererBackend& backend)> body) {
            WithWebGpuBackend(GpuDepthOfField::kWidth, GpuDepthOfField::kHeight, body);
        }

    }  // namespace

    TEST(WebGpuDepthOfFieldPixelTest, WhatIsInFocusStaysSharpBeforeABlurredBackground) {
        WithDepthOfFieldBackend([](WebGpuRendererBackend& backend) { GpuDepthOfField::ExpectWhatIsInFocusToStaySharpBeforeABlurredBackground(backend); });
    }

    TEST(WebGpuDepthOfFieldPixelTest, ASharpObjectHasNoHalo) {
        WithDepthOfFieldBackend([](WebGpuRendererBackend& backend) { GpuDepthOfField::ExpectNoHaloAroundASharpObject(backend); });
    }

    TEST(WebGpuDepthOfFieldPixelTest, WhatIsBeforeTheFocusSpreadsPastItsSilhouette) {
        WithDepthOfFieldBackend([](WebGpuRendererBackend& backend) { GpuDepthOfField::ExpectWhatIsBeforeTheFocusToSpreadPastItsSilhouette(backend); });
    }

    TEST(WebGpuDepthOfFieldPixelTest, TheLargestBlurBoundsTheReach) {
        WithDepthOfFieldBackend([](WebGpuRendererBackend& backend) { GpuDepthOfField::ExpectTheLargestBlurToBoundTheReach(backend); });
    }

    TEST(WebGpuDepthOfFieldPixelTest, ALargerApertureBlursMore) {
        WithDepthOfFieldBackend([](WebGpuRendererBackend& backend) { GpuDepthOfField::ExpectALargerApertureToBlurMore(backend); });
    }

    TEST(WebGpuDepthOfFieldPixelTest, TheFocusDistanceMovesWhatIsSharp) {
        WithDepthOfFieldBackend([](WebGpuRendererBackend& backend) { GpuDepthOfField::ExpectTheFocusDistanceToMoveWhatIsSharp(backend); });
    }

    TEST(WebGpuDepthOfFieldPixelTest, WhereNothingIsIsBlurredAsEndlesslyFar) {
        WithDepthOfFieldBackend([](WebGpuRendererBackend& backend) { GpuDepthOfField::ExpectWhereNothingIsToBeBlurredAsEndlesslyFar(backend); });
    }

    TEST(WebGpuDepthOfFieldPixelTest, TurnedOffItLeavesThePictureAsItWas) {
        WithDepthOfFieldBackend([](WebGpuRendererBackend& backend) { GpuDepthOfField::ExpectTheEffectTurnedOffToLeaveThePictureAsItWas(backend); });
    }

    TEST(WebGpuDepthOfFieldPixelTest, TheBloomFollowsTheBlurredPicture) {
        WithDepthOfFieldBackend([](WebGpuRendererBackend& backend) { GpuDepthOfField::ExpectTheBloomToFollowTheBlurredPicture(backend); });
    }

    TEST(WebGpuDepthOfFieldPixelTest, AScaledAndAResizedPictureBlurAsTheWholeOne) {
        WithDepthOfFieldBackend([](WebGpuRendererBackend& backend) { GpuDepthOfField::ExpectAScaledAndAResizedPictureToBlurAsTheWholeOne(backend); });
    }

}  // namespace BECore::Tests
