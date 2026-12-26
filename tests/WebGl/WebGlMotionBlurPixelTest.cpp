#include <Common/GpuMotionBlurCases.h>
#include <WebGl/WebGlTestSupport.h>

// The cases need no shader of their own: the shaders of the blur come cooked from the desktop build, as for GpuHdr's tonemap cases

namespace BECore::Tests {

    namespace {

        void WithMotionBlurBackend(FunctionRef<void(WebGlRendererBackend& backend)> body) {
            WithWebGlBackend(GpuMotionBlur::kWidth, GpuMotionBlur::kHeight, body);
        }

    }  // namespace

    TEST(WebGlMotionBlurPixelTest, APanSmearsTheEdgesAcrossItOnly) {
        WithMotionBlurBackend([](WebGlRendererBackend& backend) { GpuMotionBlur::ExpectAPanToSmearTheEdgesAcrossItOnly(backend); });
    }

    TEST(WebGlMotionBlurPixelTest, ADiagonalPanSmearsTheSidesAcrossItOnly) {
        WithMotionBlurBackend([](WebGlRendererBackend& backend) { GpuMotionBlur::ExpectADiagonalPanToSmearTheSidesAcrossItOnly(backend); });
    }

    TEST(WebGlMotionBlurPixelTest, TheStrengthSetsTheLengthOfTheStreak) {
        WithMotionBlurBackend([](WebGlRendererBackend& backend) { GpuMotionBlur::ExpectTheStrengthToSetTheLengthOfTheStreak(backend); });
    }

    TEST(WebGlMotionBlurPixelTest, TheLongestStreakCapsIt) {
        WithMotionBlurBackend([](WebGlRendererBackend& backend) { GpuMotionBlur::ExpectTheLongestStreakToCapIt(backend); });
    }

    TEST(WebGlMotionBlurPixelTest, HalfTheStepInHalfTheTimeGivesTheSameStreak) {
        WithMotionBlurBackend([](WebGlRendererBackend& backend) { GpuMotionBlur::ExpectHalfTheStepInHalfTheTimeToGiveTheSameStreak(backend); });
    }

    TEST(WebGlMotionBlurPixelTest, WhatMovesWithTheCameraStaysSharp) {
        WithMotionBlurBackend([](WebGlRendererBackend& backend) { GpuMotionBlur::ExpectWhatMovesWithTheCameraToStaySharp(backend); });
    }

    TEST(WebGlMotionBlurPixelTest, AMovingBarReachesPastItsOutline) {
        WithMotionBlurBackend([](WebGlRendererBackend& backend) { GpuMotionBlur::ExpectAMovingBarToReachPastItsOutline(backend); });
    }

    TEST(WebGlMotionBlurPixelTest, ASpinningCrossSmearsItsArmsAndKeepsItsHub) {
        WithMotionBlurBackend([](WebGlRendererBackend& backend) { GpuMotionBlur::ExpectASpinningCrossToSmearItsArmsAndKeepItsHub(backend); });
    }

    TEST(WebGlMotionBlurPixelTest, AStillSceneTheFirstPictureAndACutAreSharp) {
        WithMotionBlurBackend([](WebGlRendererBackend& backend) { GpuMotionBlur::ExpectAStillSceneTheFirstPictureAndACutToBeSharp(backend); });
    }

    TEST(WebGlMotionBlurPixelTest, OneMomentDrawnTwiceHasTheSameBytes) {
        WithMotionBlurBackend([](WebGlRendererBackend& backend) { GpuMotionBlur::ExpectOneMomentDrawnTwiceToHaveTheSameBytes(backend); });
    }

    TEST(WebGlMotionBlurPixelTest, AScaledPictureSmearsAsFar) {
        WithMotionBlurBackend([](WebGlRendererBackend& backend) { GpuMotionBlur::ExpectAScaledPictureToSmearAsFar(backend); });
    }

}  // namespace BECore::Tests
