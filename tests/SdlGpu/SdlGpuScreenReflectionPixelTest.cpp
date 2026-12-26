#include <Common/GpuScreenReflectionCases.h>
#include <SdlGpu/SdlGpuTestSupport.h>

namespace BECore::Tests {

    namespace {

        void ForEachReflectionBackend(FunctionRef<void(SdlGpuRendererBackend& backend)> body, uint32_t height = GpuScreenReflection::kHeight) {
            ForEachSdlGpuBackend(GpuScreenReflection::kWidth, height, [&body](SdlGpuRendererBackend& backend, SdlGpuDriver) { body(backend); });
        }

    }  // namespace

    TEST(SdlGpuScreenReflectionPixelTest, AMirrorFloorShowsWhatStandsOnItUpsideDown) {
        ForEachReflectionBackend([](SdlGpuRendererBackend& backend) { GpuScreenReflection::ExpectAMirrorFloorToShowWhatStandsOnItUpsideDown(backend); });
    }

    TEST(SdlGpuScreenReflectionPixelTest, AMetalFloorTintsTheReflection) {
        ForEachReflectionBackend([](SdlGpuRendererBackend& backend) { GpuScreenReflection::ExpectAMetalFloorToTintTheReflection(backend); });
    }

    TEST(SdlGpuScreenReflectionPixelTest, WhatReflectsNothingKeepsItsBytes) {
        ForEachReflectionBackend([](SdlGpuRendererBackend& backend) { GpuScreenReflection::ExpectWhatReflectsNothingToKeepItsBytes(backend); });
    }

    TEST(SdlGpuScreenReflectionPixelTest, AMissKeepsTheEnvironment) {
        ForEachReflectionBackend([](SdlGpuRendererBackend& backend) { GpuScreenReflection::ExpectAMissToKeepTheEnvironment(backend); });
    }

    TEST(SdlGpuScreenReflectionPixelTest, AHitReplacesTheEnvironment) {
        ForEachReflectionBackend([](SdlGpuRendererBackend& backend) { GpuScreenReflection::ExpectAHitToReplaceTheEnvironment(backend); });
    }

    TEST(SdlGpuScreenReflectionPixelTest, TheReflectionFadesTowardsTheScreensBorders) {
        ForEachReflectionBackend([](SdlGpuRendererBackend& backend) { GpuScreenReflection::ExpectTheReflectionToFadeTowardsTheScreensBorders(backend); });
    }

    TEST(SdlGpuScreenReflectionPixelTest, TheBlurGrowsWithRoughnessAndDistance) {
        ForEachReflectionBackend([](SdlGpuRendererBackend& backend) { GpuScreenReflection::ExpectTheBlurToGrowWithRoughnessAndDistance(backend); });
    }

    TEST(SdlGpuScreenReflectionPixelTest, EveryBlurLevelReadsItsOwnTile) {
        ForEachReflectionBackend([](SdlGpuRendererBackend& backend) { GpuScreenReflection::ExpectEveryBlurLevelToReadItsOwnTile(backend); });
    }

    TEST(SdlGpuScreenReflectionPixelTest, ALongRayDoesNotPassOverAThinThing) {
        ForEachReflectionBackend([](SdlGpuRendererBackend& backend) { GpuScreenReflection::ExpectALongRayNotToPassOverAThinThing(backend); }, GpuScreenReflection::kTallHeight);
    }

    TEST(SdlGpuScreenReflectionPixelTest, AThinThingInFrontDoesNotSmear) {
        ForEachReflectionBackend([](SdlGpuRendererBackend& backend) { GpuScreenReflection::ExpectAThinThingInFrontNotToSmear(backend); });
    }

    TEST(SdlGpuScreenReflectionPixelTest, OneBatchReflectsOnlyWhereItsMapIsSmooth) {
        ForEachReflectionBackend([](SdlGpuRendererBackend& backend) { GpuScreenReflection::ExpectOneBatchToReflectOnlyWhereItsMapIsSmooth(backend); });
    }

    TEST(SdlGpuScreenReflectionPixelTest, ANormalMapBendsTheReflection) {
        ForEachReflectionBackend([](SdlGpuRendererBackend& backend) { GpuScreenReflection::ExpectANormalMapToBendTheReflection(backend); });
    }

    TEST(SdlGpuScreenReflectionPixelTest, SeeThroughThingsLieOverTheReflections) {
        ForEachReflectionBackend([](SdlGpuRendererBackend& backend) { GpuScreenReflection::ExpectSeeThroughThingsToLieOverTheReflections(backend); });
    }

    TEST(SdlGpuScreenReflectionPixelTest, ADecalAndReflectionsTogether) {
        ForEachReflectionBackend([](SdlGpuRendererBackend& backend) { GpuScreenReflection::ExpectADecalAndReflectionsTogether(backend); });
    }

    TEST(SdlGpuScreenReflectionPixelTest, AMomentDrawnTwiceRepeats) {
        ForEachReflectionBackend([](SdlGpuRendererBackend& backend) { GpuScreenReflection::ExpectAMomentDrawnTwiceToRepeat(backend); });
    }

}  // namespace BECore::Tests
