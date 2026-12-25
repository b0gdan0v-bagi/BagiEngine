#include <Common/GpuDepthOfFieldCases.h>
#include <WebGl/WebGlTestSupport.h>

// The depth of field of the post chain on the WebGL backend. The cases need no shader of their own: the shaders of the effect, of the bloom and
// the tonemap come cooked from the desktop build, as for GpuHdr's tonemap cases

namespace BECore::Tests {

    namespace {

        void WithDepthOfFieldBackend(FunctionRef<void(WebGlRendererBackend& backend)> body) {
            WithWebGlBackend(GpuDepthOfField::kWidth, GpuDepthOfField::kHeight, body);
        }

    }  // namespace

    TEST(WebGlDepthOfFieldPixelTest, WhatIsInFocusStaysSharpBeforeABlurredBackground) {
        WithDepthOfFieldBackend([](WebGlRendererBackend& backend) { GpuDepthOfField::ExpectWhatIsInFocusToStaySharpBeforeABlurredBackground(backend); });
    }

    TEST(WebGlDepthOfFieldPixelTest, ASharpObjectHasNoHalo) {
        WithDepthOfFieldBackend([](WebGlRendererBackend& backend) { GpuDepthOfField::ExpectNoHaloAroundASharpObject(backend); });
    }

    TEST(WebGlDepthOfFieldPixelTest, WhatIsBeforeTheFocusSpreadsPastItsSilhouette) {
        WithDepthOfFieldBackend([](WebGlRendererBackend& backend) { GpuDepthOfField::ExpectWhatIsBeforeTheFocusToSpreadPastItsSilhouette(backend); });
    }

    TEST(WebGlDepthOfFieldPixelTest, TheLargestBlurBoundsTheReach) {
        WithDepthOfFieldBackend([](WebGlRendererBackend& backend) { GpuDepthOfField::ExpectTheLargestBlurToBoundTheReach(backend); });
    }

    TEST(WebGlDepthOfFieldPixelTest, ALargerApertureBlursMore) {
        WithDepthOfFieldBackend([](WebGlRendererBackend& backend) { GpuDepthOfField::ExpectALargerApertureToBlurMore(backend); });
    }

    TEST(WebGlDepthOfFieldPixelTest, TheFocusDistanceMovesWhatIsSharp) {
        WithDepthOfFieldBackend([](WebGlRendererBackend& backend) { GpuDepthOfField::ExpectTheFocusDistanceToMoveWhatIsSharp(backend); });
    }

    TEST(WebGlDepthOfFieldPixelTest, WhereNothingIsIsBlurredAsEndlesslyFar) {
        WithDepthOfFieldBackend([](WebGlRendererBackend& backend) { GpuDepthOfField::ExpectWhereNothingIsToBeBlurredAsEndlesslyFar(backend); });
    }

    TEST(WebGlDepthOfFieldPixelTest, TurnedOffItLeavesThePictureAsItWas) {
        WithDepthOfFieldBackend([](WebGlRendererBackend& backend) { GpuDepthOfField::ExpectTheEffectTurnedOffToLeaveThePictureAsItWas(backend); });
    }

    TEST(WebGlDepthOfFieldPixelTest, TheBloomFollowsTheBlurredPicture) {
        WithDepthOfFieldBackend([](WebGlRendererBackend& backend) { GpuDepthOfField::ExpectTheBloomToFollowTheBlurredPicture(backend); });
    }

    TEST(WebGlDepthOfFieldPixelTest, AScaledAndAResizedPictureBlurAsTheWholeOne) {
        WithDepthOfFieldBackend([](WebGlRendererBackend& backend) { GpuDepthOfField::ExpectAScaledAndAResizedPictureToBlurAsTheWholeOne(backend); });
    }

}  // namespace BECore::Tests
