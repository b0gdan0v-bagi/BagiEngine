#include <Common/GpuScreenReflectionCases.h>
#include <WebGpu/WebGpuTestSupport.h>

// The cases need no shader of their own: the shaders of the reflections come cooked from the desktop build, as for GpuHdr's tonemap cases

namespace BECore::Tests {

    namespace {

        void WithReflectionBackend(FunctionRef<void(WebGpuRendererBackend& backend)> body, uint32_t height = GpuScreenReflection::kHeight) {
            WithWebGpuBackend(GpuScreenReflection::kWidth, height, body);
        }

    }  // namespace

    TEST(WebGpuScreenReflectionPixelTest, AMirrorFloorShowsWhatStandsOnItUpsideDown) {
        WithReflectionBackend([](WebGpuRendererBackend& backend) { GpuScreenReflection::ExpectAMirrorFloorToShowWhatStandsOnItUpsideDown(backend); });
    }

    TEST(WebGpuScreenReflectionPixelTest, AMetalFloorTintsTheReflection) {
        WithReflectionBackend([](WebGpuRendererBackend& backend) { GpuScreenReflection::ExpectAMetalFloorToTintTheReflection(backend); });
    }

    TEST(WebGpuScreenReflectionPixelTest, WhatReflectsNothingKeepsItsBytes) {
        WithReflectionBackend([](WebGpuRendererBackend& backend) { GpuScreenReflection::ExpectWhatReflectsNothingToKeepItsBytes(backend); });
    }

    TEST(WebGpuScreenReflectionPixelTest, AMissKeepsTheEnvironment) {
        WithReflectionBackend([](WebGpuRendererBackend& backend) { GpuScreenReflection::ExpectAMissToKeepTheEnvironment(backend); });
    }

    TEST(WebGpuScreenReflectionPixelTest, AHitReplacesTheEnvironment) {
        WithReflectionBackend([](WebGpuRendererBackend& backend) { GpuScreenReflection::ExpectAHitToReplaceTheEnvironment(backend); });
    }

    TEST(WebGpuScreenReflectionPixelTest, TheReflectionFadesTowardsTheScreensBorders) {
        WithReflectionBackend([](WebGpuRendererBackend& backend) { GpuScreenReflection::ExpectTheReflectionToFadeTowardsTheScreensBorders(backend); });
    }

    TEST(WebGpuScreenReflectionPixelTest, TheBlurGrowsWithRoughnessAndDistance) {
        WithReflectionBackend([](WebGpuRendererBackend& backend) { GpuScreenReflection::ExpectTheBlurToGrowWithRoughnessAndDistance(backend); });
    }

    TEST(WebGpuScreenReflectionPixelTest, EveryBlurLevelReadsItsOwnTile) {
        WithReflectionBackend([](WebGpuRendererBackend& backend) { GpuScreenReflection::ExpectEveryBlurLevelToReadItsOwnTile(backend); });
    }

    TEST(WebGpuScreenReflectionPixelTest, ALongRayDoesNotPassOverAThinThing) {
        WithReflectionBackend([](WebGpuRendererBackend& backend) { GpuScreenReflection::ExpectALongRayNotToPassOverAThinThing(backend); }, GpuScreenReflection::kTallHeight);
    }

    TEST(WebGpuScreenReflectionPixelTest, AThinThingInFrontDoesNotSmear) {
        WithReflectionBackend([](WebGpuRendererBackend& backend) { GpuScreenReflection::ExpectAThinThingInFrontNotToSmear(backend); });
    }

    TEST(WebGpuScreenReflectionPixelTest, OneBatchReflectsOnlyWhereItsMapIsSmooth) {
        WithReflectionBackend([](WebGpuRendererBackend& backend) { GpuScreenReflection::ExpectOneBatchToReflectOnlyWhereItsMapIsSmooth(backend); });
    }

    TEST(WebGpuScreenReflectionPixelTest, ANormalMapBendsTheReflection) {
        WithReflectionBackend([](WebGpuRendererBackend& backend) { GpuScreenReflection::ExpectANormalMapToBendTheReflection(backend); });
    }

    TEST(WebGpuScreenReflectionPixelTest, SeeThroughThingsLieOverTheReflections) {
        WithReflectionBackend([](WebGpuRendererBackend& backend) { GpuScreenReflection::ExpectSeeThroughThingsToLieOverTheReflections(backend); });
    }

    TEST(WebGpuScreenReflectionPixelTest, ADecalAndReflectionsTogether) {
        WithReflectionBackend([](WebGpuRendererBackend& backend) { GpuScreenReflection::ExpectADecalAndReflectionsTogether(backend); });
    }

    TEST(WebGpuScreenReflectionPixelTest, AMomentDrawnTwiceRepeats) {
        WithReflectionBackend([](WebGpuRendererBackend& backend) { GpuScreenReflection::ExpectAMomentDrawnTwiceToRepeat(backend); });
    }

}  // namespace BECore::Tests
