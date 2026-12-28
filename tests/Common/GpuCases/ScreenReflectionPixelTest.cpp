#include <Common/GpuCases/GpuTestBackend.h>
#include <Common/GpuScreenReflectionCases.h>

// The cases need no shader of their own: a page has the shaders of the reflections cooked by the desktop build

namespace BECore::Tests {

    namespace {

        void ForEachReflectionBackend(FunctionRef<void(IRenderer& backend)> body, uint32_t height = GpuScreenReflection::kHeight) {
            GpuBackend::ForEach(GpuScreenReflection::kWidth, height, body);
        }

    }  // namespace

    TEST(BE_GPU_SUITE(ScreenReflectionPixelTest), AMirrorFloorShowsWhatStandsOnItUpsideDown) {
        ForEachReflectionBackend([](IRenderer& backend) { GpuScreenReflection::ExpectAMirrorFloorToShowWhatStandsOnItUpsideDown(backend); });
    }

    TEST(BE_GPU_SUITE(ScreenReflectionPixelTest), AMetalFloorTintsTheReflection) {
        ForEachReflectionBackend([](IRenderer& backend) { GpuScreenReflection::ExpectAMetalFloorToTintTheReflection(backend); });
    }

    TEST(BE_GPU_SUITE(ScreenReflectionPixelTest), WhatReflectsNothingKeepsItsBytes) {
        ForEachReflectionBackend([](IRenderer& backend) { GpuScreenReflection::ExpectWhatReflectsNothingToKeepItsBytes(backend); });
    }

    TEST(BE_GPU_SUITE(ScreenReflectionPixelTest), AMissKeepsTheEnvironment) {
        ForEachReflectionBackend([](IRenderer& backend) { GpuScreenReflection::ExpectAMissToKeepTheEnvironment(backend); });
    }

    TEST(BE_GPU_SUITE(ScreenReflectionPixelTest), AHitReplacesTheEnvironment) {
        ForEachReflectionBackend([](IRenderer& backend) { GpuScreenReflection::ExpectAHitToReplaceTheEnvironment(backend); });
    }

    TEST(BE_GPU_SUITE(ScreenReflectionPixelTest), TheReflectionFadesTowardsTheScreensBorders) {
        ForEachReflectionBackend([](IRenderer& backend) { GpuScreenReflection::ExpectTheReflectionToFadeTowardsTheScreensBorders(backend); });
    }

    TEST(BE_GPU_SUITE(ScreenReflectionPixelTest), TheBlurGrowsWithRoughnessAndDistance) {
        ForEachReflectionBackend([](IRenderer& backend) { GpuScreenReflection::ExpectTheBlurToGrowWithRoughnessAndDistance(backend); });
    }

    TEST(BE_GPU_SUITE(ScreenReflectionPixelTest), EveryBlurLevelReadsItsOwnTile) {
        ForEachReflectionBackend([](IRenderer& backend) { GpuScreenReflection::ExpectEveryBlurLevelToReadItsOwnTile(backend); });
    }

    TEST(BE_GPU_SUITE(ScreenReflectionPixelTest), ALongRayDoesNotPassOverAThinThing) {
        ForEachReflectionBackend([](IRenderer& backend) { GpuScreenReflection::ExpectALongRayNotToPassOverAThinThing(backend); }, GpuScreenReflection::kTallHeight);
    }

    TEST(BE_GPU_SUITE(ScreenReflectionPixelTest), AThinThingInFrontDoesNotSmear) {
        ForEachReflectionBackend([](IRenderer& backend) { GpuScreenReflection::ExpectAThinThingInFrontNotToSmear(backend); });
    }

    TEST(BE_GPU_SUITE(ScreenReflectionPixelTest), OneBatchReflectsOnlyWhereItsMapIsSmooth) {
        ForEachReflectionBackend([](IRenderer& backend) { GpuScreenReflection::ExpectOneBatchToReflectOnlyWhereItsMapIsSmooth(backend); });
    }

    TEST(BE_GPU_SUITE(ScreenReflectionPixelTest), ANormalMapBendsTheReflection) {
        ForEachReflectionBackend([](IRenderer& backend) { GpuScreenReflection::ExpectANormalMapToBendTheReflection(backend); });
    }

    TEST(BE_GPU_SUITE(ScreenReflectionPixelTest), SeeThroughThingsLieOverTheReflections) {
        ForEachReflectionBackend([](IRenderer& backend) { GpuScreenReflection::ExpectSeeThroughThingsToLieOverTheReflections(backend); });
    }

    TEST(BE_GPU_SUITE(ScreenReflectionPixelTest), ADecalAndReflectionsTogether) {
        ForEachReflectionBackend([](IRenderer& backend) { GpuScreenReflection::ExpectADecalAndReflectionsTogether(backend); });
    }

    TEST(BE_GPU_SUITE(ScreenReflectionPixelTest), AMomentDrawnTwiceRepeats) {
        ForEachReflectionBackend([](IRenderer& backend) { GpuScreenReflection::ExpectAMomentDrawnTwiceToRepeat(backend); });
    }

}  // namespace BECore::Tests
