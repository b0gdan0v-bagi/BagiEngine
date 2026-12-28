#include <Common/GpuCases/GpuTestBackend.h>
#include <Common/GpuMotionBlurCases.h>

// The cases need no shader of their own: a page has the shaders of the blur cooked by the desktop build

namespace BECore::Tests {

    namespace {

        void ForEachMotionBlurBackend(FunctionRef<void(IRenderer&)> body) {
            GpuBackend::ForEach(GpuMotionBlur::kWidth, GpuMotionBlur::kHeight, body);
        }

    }  // namespace

    TEST(BE_GPU_SUITE(MotionBlurPixelTest), APanSmearsTheEdgesAcrossItOnly) {
        ForEachMotionBlurBackend([](IRenderer& backend) { GpuMotionBlur::ExpectAPanToSmearTheEdgesAcrossItOnly(backend); });
    }

    TEST(BE_GPU_SUITE(MotionBlurPixelTest), ADiagonalPanSmearsTheSidesAcrossItOnly) {
        ForEachMotionBlurBackend([](IRenderer& backend) { GpuMotionBlur::ExpectADiagonalPanToSmearTheSidesAcrossItOnly(backend); });
    }

    TEST(BE_GPU_SUITE(MotionBlurPixelTest), TheStrengthSetsTheLengthOfTheStreak) {
        ForEachMotionBlurBackend([](IRenderer& backend) { GpuMotionBlur::ExpectTheStrengthToSetTheLengthOfTheStreak(backend); });
    }

    TEST(BE_GPU_SUITE(MotionBlurPixelTest), TheLongestStreakCapsIt) {
        ForEachMotionBlurBackend([](IRenderer& backend) { GpuMotionBlur::ExpectTheLongestStreakToCapIt(backend); });
    }

    TEST(BE_GPU_SUITE(MotionBlurPixelTest), HalfTheStepInHalfTheTimeGivesTheSameStreak) {
        ForEachMotionBlurBackend([](IRenderer& backend) { GpuMotionBlur::ExpectHalfTheStepInHalfTheTimeToGiveTheSameStreak(backend); });
    }

    TEST(BE_GPU_SUITE(MotionBlurPixelTest), WhatMovesWithTheCameraStaysSharp) {
        ForEachMotionBlurBackend([](IRenderer& backend) { GpuMotionBlur::ExpectWhatMovesWithTheCameraToStaySharp(backend); });
    }

    TEST(BE_GPU_SUITE(MotionBlurPixelTest), AMovingBarReachesPastItsOutline) {
        ForEachMotionBlurBackend([](IRenderer& backend) { GpuMotionBlur::ExpectAMovingBarToReachPastItsOutline(backend); });
    }

    TEST(BE_GPU_SUITE(MotionBlurPixelTest), ASpinningCrossSmearsItsArmsAndKeepsItsHub) {
        ForEachMotionBlurBackend([](IRenderer& backend) { GpuMotionBlur::ExpectASpinningCrossToSmearItsArmsAndKeepItsHub(backend); });
    }

    TEST(BE_GPU_SUITE(MotionBlurPixelTest), AStillSceneTheFirstPictureAndACutAreSharp) {
        ForEachMotionBlurBackend([](IRenderer& backend) { GpuMotionBlur::ExpectAStillSceneTheFirstPictureAndACutToBeSharp(backend); });
    }

    TEST(BE_GPU_SUITE(MotionBlurPixelTest), OneMomentDrawnTwiceHasTheSameBytes) {
        ForEachMotionBlurBackend([](IRenderer& backend) { GpuMotionBlur::ExpectOneMomentDrawnTwiceToHaveTheSameBytes(backend); });
    }

    TEST(BE_GPU_SUITE(MotionBlurPixelTest), AScaledPictureSmearsAsFar) {
        ForEachMotionBlurBackend([](IRenderer& backend) { GpuMotionBlur::ExpectAScaledPictureToSmearAsFar(backend); });
    }

}  // namespace BECore::Tests
