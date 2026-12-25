#include <Common/GpuDepthOfFieldCases.h>
#include <CoreVulkan/VulkanRendererBackend.h>
#include <Vulkan/VulkanTestSupport.h>

namespace BECore::Tests {

    namespace {

        void ForEachDepthOfFieldBackend(FunctionRef<void(VulkanRendererBackend& backend)> body) {
            ForEachOffscreenBackend(GpuDepthOfField::kWidth, GpuDepthOfField::kHeight, body);
        }

    }  // namespace

    TEST(VulkanGpuDepthOfFieldPixelTest, WhatIsInFocusStaysSharpBeforeABlurredBackground) {
        ForEachDepthOfFieldBackend([](VulkanRendererBackend& backend) { GpuDepthOfField::ExpectWhatIsInFocusToStaySharpBeforeABlurredBackground(backend); });
    }

    TEST(VulkanGpuDepthOfFieldPixelTest, ASharpObjectHasNoHalo) {
        ForEachDepthOfFieldBackend([](VulkanRendererBackend& backend) { GpuDepthOfField::ExpectNoHaloAroundASharpObject(backend); });
    }

    TEST(VulkanGpuDepthOfFieldPixelTest, WhatIsBeforeTheFocusSpreadsPastItsSilhouette) {
        ForEachDepthOfFieldBackend([](VulkanRendererBackend& backend) { GpuDepthOfField::ExpectWhatIsBeforeTheFocusToSpreadPastItsSilhouette(backend); });
    }

    TEST(VulkanGpuDepthOfFieldPixelTest, TheLargestBlurBoundsTheReach) {
        ForEachDepthOfFieldBackend([](VulkanRendererBackend& backend) { GpuDepthOfField::ExpectTheLargestBlurToBoundTheReach(backend); });
    }

    TEST(VulkanGpuDepthOfFieldPixelTest, ALargerApertureBlursMore) {
        ForEachDepthOfFieldBackend([](VulkanRendererBackend& backend) { GpuDepthOfField::ExpectALargerApertureToBlurMore(backend); });
    }

    TEST(VulkanGpuDepthOfFieldPixelTest, TheFocusDistanceMovesWhatIsSharp) {
        ForEachDepthOfFieldBackend([](VulkanRendererBackend& backend) { GpuDepthOfField::ExpectTheFocusDistanceToMoveWhatIsSharp(backend); });
    }

    TEST(VulkanGpuDepthOfFieldPixelTest, WhereNothingIsIsBlurredAsEndlesslyFar) {
        ForEachDepthOfFieldBackend([](VulkanRendererBackend& backend) { GpuDepthOfField::ExpectWhereNothingIsToBeBlurredAsEndlesslyFar(backend); });
    }

    TEST(VulkanGpuDepthOfFieldPixelTest, TurnedOffItLeavesThePictureAsItWas) {
        ForEachDepthOfFieldBackend([](VulkanRendererBackend& backend) { GpuDepthOfField::ExpectTheEffectTurnedOffToLeaveThePictureAsItWas(backend); });
    }

    TEST(VulkanGpuDepthOfFieldPixelTest, TheBloomFollowsTheBlurredPicture) {
        ForEachDepthOfFieldBackend([](VulkanRendererBackend& backend) { GpuDepthOfField::ExpectTheBloomToFollowTheBlurredPicture(backend); });
    }

    TEST(VulkanGpuDepthOfFieldPixelTest, AScaledAndAResizedPictureBlurAsTheWholeOne) {
        ForEachDepthOfFieldBackend([](VulkanRendererBackend& backend) { GpuDepthOfField::ExpectAScaledAndAResizedPictureToBlurAsTheWholeOne(backend); });
    }

}  // namespace BECore::Tests
