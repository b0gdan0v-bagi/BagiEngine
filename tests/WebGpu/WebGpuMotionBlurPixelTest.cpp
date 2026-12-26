#include <Common/GpuMotionBlurCases.h>
#include <WebGpu/WebGpuTestSupport.h>

// The cases need no shader of their own: the shaders of the blur come cooked from the desktop build, as for GpuHdr's tonemap cases

namespace BECore::Tests {

    namespace {

        void WithMotionBlurBackend(FunctionRef<void(WebGpuRendererBackend& backend)> body) {
            WithWebGpuBackend(GpuMotionBlur::kWidth, GpuMotionBlur::kHeight, body);
        }

    }  // namespace

    TEST(WebGpuMotionBlurPixelTest, APanSmearsTheEdgesAcrossItOnly) {
        WithMotionBlurBackend([](WebGpuRendererBackend& backend) { GpuMotionBlur::ExpectAPanToSmearTheEdgesAcrossItOnly(backend); });
    }

    TEST(WebGpuMotionBlurPixelTest, ADiagonalPanSmearsTheSidesAcrossItOnly) {
        WithMotionBlurBackend([](WebGpuRendererBackend& backend) { GpuMotionBlur::ExpectADiagonalPanToSmearTheSidesAcrossItOnly(backend); });
    }

    TEST(WebGpuMotionBlurPixelTest, TheStrengthSetsTheLengthOfTheStreak) {
        WithMotionBlurBackend([](WebGpuRendererBackend& backend) { GpuMotionBlur::ExpectTheStrengthToSetTheLengthOfTheStreak(backend); });
    }

    TEST(WebGpuMotionBlurPixelTest, TheLongestStreakCapsIt) {
        WithMotionBlurBackend([](WebGpuRendererBackend& backend) { GpuMotionBlur::ExpectTheLongestStreakToCapIt(backend); });
    }

    TEST(WebGpuMotionBlurPixelTest, HalfTheStepInHalfTheTimeGivesTheSameStreak) {
        WithMotionBlurBackend([](WebGpuRendererBackend& backend) { GpuMotionBlur::ExpectHalfTheStepInHalfTheTimeToGiveTheSameStreak(backend); });
    }

    TEST(WebGpuMotionBlurPixelTest, WhatMovesWithTheCameraStaysSharp) {
        WithMotionBlurBackend([](WebGpuRendererBackend& backend) { GpuMotionBlur::ExpectWhatMovesWithTheCameraToStaySharp(backend); });
    }

    TEST(WebGpuMotionBlurPixelTest, AMovingBarReachesPastItsOutline) {
        WithMotionBlurBackend([](WebGpuRendererBackend& backend) { GpuMotionBlur::ExpectAMovingBarToReachPastItsOutline(backend); });
    }

    TEST(WebGpuMotionBlurPixelTest, ASpinningCrossSmearsItsArmsAndKeepsItsHub) {
        WithMotionBlurBackend([](WebGpuRendererBackend& backend) { GpuMotionBlur::ExpectASpinningCrossToSmearItsArmsAndKeepItsHub(backend); });
    }

    TEST(WebGpuMotionBlurPixelTest, AStillSceneTheFirstPictureAndACutAreSharp) {
        WithMotionBlurBackend([](WebGpuRendererBackend& backend) { GpuMotionBlur::ExpectAStillSceneTheFirstPictureAndACutToBeSharp(backend); });
    }

    TEST(WebGpuMotionBlurPixelTest, OneMomentDrawnTwiceHasTheSameBytes) {
        WithMotionBlurBackend([](WebGpuRendererBackend& backend) { GpuMotionBlur::ExpectOneMomentDrawnTwiceToHaveTheSameBytes(backend); });
    }

    TEST(WebGpuMotionBlurPixelTest, AScaledPictureSmearsAsFar) {
        WithMotionBlurBackend([](WebGpuRendererBackend& backend) { GpuMotionBlur::ExpectAScaledPictureToSmearAsFar(backend); });
    }

}  // namespace BECore::Tests
