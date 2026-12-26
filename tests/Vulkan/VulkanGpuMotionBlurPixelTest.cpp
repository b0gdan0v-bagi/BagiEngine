#include <Common/GpuMotionBlurCases.h>
#include <CoreVulkan/VulkanRendererBackend.h>
#include <Vulkan/VulkanTestSupport.h>

namespace BECore::Tests {

    namespace {

        void ForEachMotionBlurBackend(FunctionRef<void(VulkanRendererBackend& backend)> body) {
            ForEachOffscreenBackend(GpuMotionBlur::kWidth, GpuMotionBlur::kHeight, body);
        }

    }  // namespace

    TEST(VulkanGpuMotionBlurPixelTest, APanSmearsTheEdgesAcrossItOnly) {
        ForEachMotionBlurBackend([](VulkanRendererBackend& backend) { GpuMotionBlur::ExpectAPanToSmearTheEdgesAcrossItOnly(backend); });
    }

    TEST(VulkanGpuMotionBlurPixelTest, ADiagonalPanSmearsTheSidesAcrossItOnly) {
        ForEachMotionBlurBackend([](VulkanRendererBackend& backend) { GpuMotionBlur::ExpectADiagonalPanToSmearTheSidesAcrossItOnly(backend); });
    }

    TEST(VulkanGpuMotionBlurPixelTest, TheStrengthSetsTheLengthOfTheStreak) {
        ForEachMotionBlurBackend([](VulkanRendererBackend& backend) { GpuMotionBlur::ExpectTheStrengthToSetTheLengthOfTheStreak(backend); });
    }

    TEST(VulkanGpuMotionBlurPixelTest, TheLongestStreakCapsIt) {
        ForEachMotionBlurBackend([](VulkanRendererBackend& backend) { GpuMotionBlur::ExpectTheLongestStreakToCapIt(backend); });
    }

    TEST(VulkanGpuMotionBlurPixelTest, HalfTheStepInHalfTheTimeGivesTheSameStreak) {
        ForEachMotionBlurBackend([](VulkanRendererBackend& backend) { GpuMotionBlur::ExpectHalfTheStepInHalfTheTimeToGiveTheSameStreak(backend); });
    }

    TEST(VulkanGpuMotionBlurPixelTest, WhatMovesWithTheCameraStaysSharp) {
        ForEachMotionBlurBackend([](VulkanRendererBackend& backend) { GpuMotionBlur::ExpectWhatMovesWithTheCameraToStaySharp(backend); });
    }

    TEST(VulkanGpuMotionBlurPixelTest, AMovingBarReachesPastItsOutline) {
        ForEachMotionBlurBackend([](VulkanRendererBackend& backend) { GpuMotionBlur::ExpectAMovingBarToReachPastItsOutline(backend); });
    }

    TEST(VulkanGpuMotionBlurPixelTest, ASpinningCrossSmearsItsArmsAndKeepsItsHub) {
        ForEachMotionBlurBackend([](VulkanRendererBackend& backend) { GpuMotionBlur::ExpectASpinningCrossToSmearItsArmsAndKeepItsHub(backend); });
    }

    TEST(VulkanGpuMotionBlurPixelTest, AStillSceneTheFirstPictureAndACutAreSharp) {
        ForEachMotionBlurBackend([](VulkanRendererBackend& backend) { GpuMotionBlur::ExpectAStillSceneTheFirstPictureAndACutToBeSharp(backend); });
    }

    TEST(VulkanGpuMotionBlurPixelTest, OneMomentDrawnTwiceHasTheSameBytes) {
        ForEachMotionBlurBackend([](VulkanRendererBackend& backend) { GpuMotionBlur::ExpectOneMomentDrawnTwiceToHaveTheSameBytes(backend); });
    }

    TEST(VulkanGpuMotionBlurPixelTest, AScaledPictureSmearsAsFar) {
        ForEachMotionBlurBackend([](VulkanRendererBackend& backend) { GpuMotionBlur::ExpectAScaledPictureToSmearAsFar(backend); });
    }

}  // namespace BECore::Tests
