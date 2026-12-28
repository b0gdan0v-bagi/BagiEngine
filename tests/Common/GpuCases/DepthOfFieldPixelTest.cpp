#include <Common/GpuCases/GpuTestBackend.h>
#include <Common/GpuDepthOfFieldCases.h>

// The cases need no shader of their own: a page has the shaders of the effect, the bloom and the tonemap cooked by the desktop build

namespace BECore::Tests {

    namespace {

        void ForEachDepthOfFieldBackend(FunctionRef<void(IRenderer&)> body) {
            GpuBackend::ForEach(GpuDepthOfField::kWidth, GpuDepthOfField::kHeight, body);
        }

    }  // namespace

    TEST(BE_GPU_SUITE(DepthOfFieldPixelTest), WhatIsInFocusStaysSharpBeforeABlurredBackground) {
        ForEachDepthOfFieldBackend([](IRenderer& backend) { GpuDepthOfField::ExpectWhatIsInFocusToStaySharpBeforeABlurredBackground(backend); });
    }

    TEST(BE_GPU_SUITE(DepthOfFieldPixelTest), ASharpObjectHasNoHalo) {
        ForEachDepthOfFieldBackend([](IRenderer& backend) { GpuDepthOfField::ExpectNoHaloAroundASharpObject(backend); });
    }

    TEST(BE_GPU_SUITE(DepthOfFieldPixelTest), WhatIsBeforeTheFocusSpreadsPastItsSilhouette) {
        ForEachDepthOfFieldBackend([](IRenderer& backend) { GpuDepthOfField::ExpectWhatIsBeforeTheFocusToSpreadPastItsSilhouette(backend); });
    }

    TEST(BE_GPU_SUITE(DepthOfFieldPixelTest), TheLargestBlurBoundsTheReach) {
        ForEachDepthOfFieldBackend([](IRenderer& backend) { GpuDepthOfField::ExpectTheLargestBlurToBoundTheReach(backend); });
    }

    TEST(BE_GPU_SUITE(DepthOfFieldPixelTest), ALargerApertureBlursMore) {
        ForEachDepthOfFieldBackend([](IRenderer& backend) { GpuDepthOfField::ExpectALargerApertureToBlurMore(backend); });
    }

    TEST(BE_GPU_SUITE(DepthOfFieldPixelTest), TheFocusDistanceMovesWhatIsSharp) {
        ForEachDepthOfFieldBackend([](IRenderer& backend) { GpuDepthOfField::ExpectTheFocusDistanceToMoveWhatIsSharp(backend); });
    }

    TEST(BE_GPU_SUITE(DepthOfFieldPixelTest), WhereNothingIsIsBlurredAsEndlesslyFar) {
        ForEachDepthOfFieldBackend([](IRenderer& backend) { GpuDepthOfField::ExpectWhereNothingIsToBeBlurredAsEndlesslyFar(backend); });
    }

    TEST(BE_GPU_SUITE(DepthOfFieldPixelTest), TurnedOffItLeavesThePictureAsItWas) {
        ForEachDepthOfFieldBackend([](IRenderer& backend) { GpuDepthOfField::ExpectTheEffectTurnedOffToLeaveThePictureAsItWas(backend); });
    }

    TEST(BE_GPU_SUITE(DepthOfFieldPixelTest), TheBloomFollowsTheBlurredPicture) {
        ForEachDepthOfFieldBackend([](IRenderer& backend) { GpuDepthOfField::ExpectTheBloomToFollowTheBlurredPicture(backend); });
    }

    TEST(BE_GPU_SUITE(DepthOfFieldPixelTest), AScaledAndAResizedPictureBlurAsTheWholeOne) {
        ForEachDepthOfFieldBackend([](IRenderer& backend) { GpuDepthOfField::ExpectAScaledAndAResizedPictureToBlurAsTheWholeOne(backend); });
    }

}  // namespace BECore::Tests
