#include <Common/GpuScreenReflectionCases.h>
#include <CoreVulkan/VulkanRendererBackend.h>
#include <Vulkan/VulkanTestSupport.h>

namespace BECore::Tests {

    namespace {

        void ForEachReflectionBackend(FunctionRef<void(VulkanRendererBackend& backend)> body, uint32_t height = GpuScreenReflection::kHeight) {
            ForEachOffscreenBackend(GpuScreenReflection::kWidth, height, body);
        }

    }  // namespace

    TEST(VulkanGpuScreenReflectionPixelTest, AMirrorFloorShowsWhatStandsOnItUpsideDown) {
        ForEachReflectionBackend([](VulkanRendererBackend& backend) { GpuScreenReflection::ExpectAMirrorFloorToShowWhatStandsOnItUpsideDown(backend); });
    }

    TEST(VulkanGpuScreenReflectionPixelTest, AMetalFloorTintsTheReflection) {
        ForEachReflectionBackend([](VulkanRendererBackend& backend) { GpuScreenReflection::ExpectAMetalFloorToTintTheReflection(backend); });
    }

    TEST(VulkanGpuScreenReflectionPixelTest, WhatReflectsNothingKeepsItsBytes) {
        ForEachReflectionBackend([](VulkanRendererBackend& backend) { GpuScreenReflection::ExpectWhatReflectsNothingToKeepItsBytes(backend); });
    }

    TEST(VulkanGpuScreenReflectionPixelTest, AMissKeepsTheEnvironment) {
        ForEachReflectionBackend([](VulkanRendererBackend& backend) { GpuScreenReflection::ExpectAMissToKeepTheEnvironment(backend); });
    }

    TEST(VulkanGpuScreenReflectionPixelTest, AHitReplacesTheEnvironment) {
        ForEachReflectionBackend([](VulkanRendererBackend& backend) { GpuScreenReflection::ExpectAHitToReplaceTheEnvironment(backend); });
    }

    TEST(VulkanGpuScreenReflectionPixelTest, TheReflectionFadesTowardsTheScreensBorders) {
        ForEachReflectionBackend([](VulkanRendererBackend& backend) { GpuScreenReflection::ExpectTheReflectionToFadeTowardsTheScreensBorders(backend); });
    }

    TEST(VulkanGpuScreenReflectionPixelTest, TheBlurGrowsWithRoughnessAndDistance) {
        ForEachReflectionBackend([](VulkanRendererBackend& backend) { GpuScreenReflection::ExpectTheBlurToGrowWithRoughnessAndDistance(backend); });
    }

    TEST(VulkanGpuScreenReflectionPixelTest, EveryBlurLevelReadsItsOwnTile) {
        ForEachReflectionBackend([](VulkanRendererBackend& backend) { GpuScreenReflection::ExpectEveryBlurLevelToReadItsOwnTile(backend); });
    }

    TEST(VulkanGpuScreenReflectionPixelTest, ALongRayDoesNotPassOverAThinThing) {
        ForEachReflectionBackend([](VulkanRendererBackend& backend) { GpuScreenReflection::ExpectALongRayNotToPassOverAThinThing(backend); }, GpuScreenReflection::kTallHeight);
    }

    TEST(VulkanGpuScreenReflectionPixelTest, AThinThingInFrontDoesNotSmear) {
        ForEachReflectionBackend([](VulkanRendererBackend& backend) { GpuScreenReflection::ExpectAThinThingInFrontNotToSmear(backend); });
    }

    TEST(VulkanGpuScreenReflectionPixelTest, OneBatchReflectsOnlyWhereItsMapIsSmooth) {
        ForEachReflectionBackend([](VulkanRendererBackend& backend) { GpuScreenReflection::ExpectOneBatchToReflectOnlyWhereItsMapIsSmooth(backend); });
    }

    TEST(VulkanGpuScreenReflectionPixelTest, ANormalMapBendsTheReflection) {
        ForEachReflectionBackend([](VulkanRendererBackend& backend) { GpuScreenReflection::ExpectANormalMapToBendTheReflection(backend); });
    }

    TEST(VulkanGpuScreenReflectionPixelTest, SeeThroughThingsLieOverTheReflections) {
        ForEachReflectionBackend([](VulkanRendererBackend& backend) { GpuScreenReflection::ExpectSeeThroughThingsToLieOverTheReflections(backend); });
    }

    TEST(VulkanGpuScreenReflectionPixelTest, ADecalAndReflectionsTogether) {
        ForEachReflectionBackend([](VulkanRendererBackend& backend) { GpuScreenReflection::ExpectADecalAndReflectionsTogether(backend); });
    }

    TEST(VulkanGpuScreenReflectionPixelTest, AMomentDrawnTwiceRepeats) {
        ForEachReflectionBackend([](VulkanRendererBackend& backend) { GpuScreenReflection::ExpectAMomentDrawnTwiceToRepeat(backend); });
    }

}  // namespace BECore::Tests
