#include <Common/GpuMotionBlurCases.h>
#include <SdlGpu/SdlGpuTestSupport.h>

namespace BECore::Tests {

    namespace {

        void ForEachMotionBlurBackend(FunctionRef<void(SdlGpuRendererBackend&)> body) {
            ForEachSdlGpuBackend(GpuMotionBlur::kWidth, GpuMotionBlur::kHeight, [&body](SdlGpuRendererBackend& backend, SdlGpuDriver) { body(backend); });
        }

    }  // namespace

    TEST(SdlGpuMotionBlurPixelTest, APanSmearsTheEdgesAcrossItOnly) {
        ForEachMotionBlurBackend([](SdlGpuRendererBackend& backend) { GpuMotionBlur::ExpectAPanToSmearTheEdgesAcrossItOnly(backend); });
    }

    TEST(SdlGpuMotionBlurPixelTest, ADiagonalPanSmearsTheSidesAcrossItOnly) {
        ForEachMotionBlurBackend([](SdlGpuRendererBackend& backend) { GpuMotionBlur::ExpectADiagonalPanToSmearTheSidesAcrossItOnly(backend); });
    }

    TEST(SdlGpuMotionBlurPixelTest, TheStrengthSetsTheLengthOfTheStreak) {
        ForEachMotionBlurBackend([](SdlGpuRendererBackend& backend) { GpuMotionBlur::ExpectTheStrengthToSetTheLengthOfTheStreak(backend); });
    }

    TEST(SdlGpuMotionBlurPixelTest, TheLongestStreakCapsIt) {
        ForEachMotionBlurBackend([](SdlGpuRendererBackend& backend) { GpuMotionBlur::ExpectTheLongestStreakToCapIt(backend); });
    }

    TEST(SdlGpuMotionBlurPixelTest, HalfTheStepInHalfTheTimeGivesTheSameStreak) {
        ForEachMotionBlurBackend([](SdlGpuRendererBackend& backend) { GpuMotionBlur::ExpectHalfTheStepInHalfTheTimeToGiveTheSameStreak(backend); });
    }

    TEST(SdlGpuMotionBlurPixelTest, WhatMovesWithTheCameraStaysSharp) {
        ForEachMotionBlurBackend([](SdlGpuRendererBackend& backend) { GpuMotionBlur::ExpectWhatMovesWithTheCameraToStaySharp(backend); });
    }

    TEST(SdlGpuMotionBlurPixelTest, AMovingBarReachesPastItsOutline) {
        ForEachMotionBlurBackend([](SdlGpuRendererBackend& backend) { GpuMotionBlur::ExpectAMovingBarToReachPastItsOutline(backend); });
    }

    TEST(SdlGpuMotionBlurPixelTest, ASpinningCrossSmearsItsArmsAndKeepsItsHub) {
        ForEachMotionBlurBackend([](SdlGpuRendererBackend& backend) { GpuMotionBlur::ExpectASpinningCrossToSmearItsArmsAndKeepItsHub(backend); });
    }

    TEST(SdlGpuMotionBlurPixelTest, AStillSceneTheFirstPictureAndACutAreSharp) {
        ForEachMotionBlurBackend([](SdlGpuRendererBackend& backend) { GpuMotionBlur::ExpectAStillSceneTheFirstPictureAndACutToBeSharp(backend); });
    }

    TEST(SdlGpuMotionBlurPixelTest, OneMomentDrawnTwiceHasTheSameBytes) {
        ForEachMotionBlurBackend([](SdlGpuRendererBackend& backend) { GpuMotionBlur::ExpectOneMomentDrawnTwiceToHaveTheSameBytes(backend); });
    }

    TEST(SdlGpuMotionBlurPixelTest, AScaledPictureSmearsAsFar) {
        ForEachMotionBlurBackend([](SdlGpuRendererBackend& backend) { GpuMotionBlur::ExpectAScaledPictureToSmearAsFar(backend); });
    }

}  // namespace BECore::Tests
