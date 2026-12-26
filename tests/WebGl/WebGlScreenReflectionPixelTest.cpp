#include <Common/GpuScreenReflectionCases.h>
#include <WebGl/WebGlTestSupport.h>

// The cases need no shader of their own: the shaders of the reflections come cooked from the desktop build, as for GpuHdr's tonemap cases

namespace BECore::Tests {

    namespace {

        void WithReflectionBackend(FunctionRef<void(WebGlRendererBackend& backend)> body, uint32_t height = GpuScreenReflection::kHeight) {
            WithWebGlBackend(GpuScreenReflection::kWidth, height, body);
        }

    }  // namespace

    TEST(WebGlScreenReflectionPixelTest, AMirrorFloorShowsWhatStandsOnItUpsideDown) {
        WithReflectionBackend([](WebGlRendererBackend& backend) { GpuScreenReflection::ExpectAMirrorFloorToShowWhatStandsOnItUpsideDown(backend); });
    }

    TEST(WebGlScreenReflectionPixelTest, AMetalFloorTintsTheReflection) {
        WithReflectionBackend([](WebGlRendererBackend& backend) { GpuScreenReflection::ExpectAMetalFloorToTintTheReflection(backend); });
    }

    TEST(WebGlScreenReflectionPixelTest, WhatReflectsNothingKeepsItsBytes) {
        WithReflectionBackend([](WebGlRendererBackend& backend) { GpuScreenReflection::ExpectWhatReflectsNothingToKeepItsBytes(backend); });
    }

    TEST(WebGlScreenReflectionPixelTest, AMissKeepsTheEnvironment) {
        WithReflectionBackend([](WebGlRendererBackend& backend) { GpuScreenReflection::ExpectAMissToKeepTheEnvironment(backend); });
    }

    TEST(WebGlScreenReflectionPixelTest, AHitReplacesTheEnvironment) {
        WithReflectionBackend([](WebGlRendererBackend& backend) { GpuScreenReflection::ExpectAHitToReplaceTheEnvironment(backend); });
    }

    TEST(WebGlScreenReflectionPixelTest, TheReflectionFadesTowardsTheScreensBorders) {
        WithReflectionBackend([](WebGlRendererBackend& backend) { GpuScreenReflection::ExpectTheReflectionToFadeTowardsTheScreensBorders(backend); });
    }

    TEST(WebGlScreenReflectionPixelTest, TheBlurGrowsWithRoughnessAndDistance) {
        WithReflectionBackend([](WebGlRendererBackend& backend) { GpuScreenReflection::ExpectTheBlurToGrowWithRoughnessAndDistance(backend); });
    }

    TEST(WebGlScreenReflectionPixelTest, EveryBlurLevelReadsItsOwnTile) {
        WithReflectionBackend([](WebGlRendererBackend& backend) { GpuScreenReflection::ExpectEveryBlurLevelToReadItsOwnTile(backend); });
    }

    TEST(WebGlScreenReflectionPixelTest, ALongRayDoesNotPassOverAThinThing) {
        WithReflectionBackend([](WebGlRendererBackend& backend) { GpuScreenReflection::ExpectALongRayNotToPassOverAThinThing(backend); }, GpuScreenReflection::kTallHeight);
    }

    TEST(WebGlScreenReflectionPixelTest, AThinThingInFrontDoesNotSmear) {
        WithReflectionBackend([](WebGlRendererBackend& backend) { GpuScreenReflection::ExpectAThinThingInFrontNotToSmear(backend); });
    }

    TEST(WebGlScreenReflectionPixelTest, OneBatchReflectsOnlyWhereItsMapIsSmooth) {
        WithReflectionBackend([](WebGlRendererBackend& backend) { GpuScreenReflection::ExpectOneBatchToReflectOnlyWhereItsMapIsSmooth(backend); });
    }

    TEST(WebGlScreenReflectionPixelTest, ANormalMapBendsTheReflection) {
        WithReflectionBackend([](WebGlRendererBackend& backend) { GpuScreenReflection::ExpectANormalMapToBendTheReflection(backend); });
    }

    TEST(WebGlScreenReflectionPixelTest, SeeThroughThingsLieOverTheReflections) {
        WithReflectionBackend([](WebGlRendererBackend& backend) { GpuScreenReflection::ExpectSeeThroughThingsToLieOverTheReflections(backend); });
    }

    TEST(WebGlScreenReflectionPixelTest, ADecalAndReflectionsTogether) {
        WithReflectionBackend([](WebGlRendererBackend& backend) { GpuScreenReflection::ExpectADecalAndReflectionsTogether(backend); });
    }

    TEST(WebGlScreenReflectionPixelTest, AMomentDrawnTwiceRepeats) {
        WithReflectionBackend([](WebGlRendererBackend& backend) { GpuScreenReflection::ExpectAMomentDrawnTwiceToRepeat(backend); });
    }

}  // namespace BECore::Tests
