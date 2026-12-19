#include <Common/GpuShadowCases.h>
#include <CoreVulkan/VulkanRendererBackend.h>
#include <Vulkan/VulkanTestSupport.h>

namespace BECore::Tests {

    TEST(VulkanGpuShadowPixelTest, WhatADepthOnlyPassPutIntoTheMapIsDarkAndTheRestLit) {
        ForEachOffscreenBackend(GpuShadow::kSize, GpuShadow::kSize, [](VulkanRendererBackend& backend) { GpuShadow::ExpectTheMapOfADepthOnlyPassToDarkenWhatItCovers(backend); });
    }

    TEST(VulkanGpuShadowPixelTest, AShadowEdgeMovedByAPartOfATexelGivesTheShareInBetween) {
        ForEachOffscreenBackend(GpuShadow::kSize, GpuShadow::kSize, [](VulkanRendererBackend& backend) { GpuShadow::ExpectAShadowEdgeToSoftenByThePartOfATexelItCrosses(backend); });
    }

    TEST(VulkanGpuShadowPixelTest, TheBiasGrowsWhereTheLightMeetsTheSurfaceAtASlant) {
        ForEachOffscreenBackend(GpuShadow::kSize, GpuShadow::kSize, [](VulkanRendererBackend& backend) { GpuShadow::ExpectTheBiasToGrowWithTheSlant(backend); });
    }

    TEST(VulkanGpuShadowPixelTest, ADepthTextureOfAColorPassIsSampledAndLoadedAgain) {
        ForEachOffscreenBackend(GpuShadow::kSize, GpuShadow::kSize,
                                [](VulkanRendererBackend& backend) { GpuShadow::ExpectADepthTextureOfAColorPassToBeSampledAndLoadedAgain(backend, VulkanRendererBackend::kMaxFramesInFlight); });
    }

    TEST(VulkanGpuShadowPixelTest, AMapIsSampledOverManyFramesAndReplacedWhileTheyAreInFlight) {
        ForEachOffscreenBackend(GpuShadow::kSize, GpuShadow::kSize,
                                [](VulkanRendererBackend& backend) { GpuShadow::ExpectAMapToBeSampledOverManyFramesAndReplaced(backend, VulkanRendererBackend::kMaxFramesInFlight); });
    }

    TEST(VulkanGpuShadowPixelTest, AMapNothingWroteOrTheAttachmentOfThePassIsNotSampled) {
        ForEachOffscreenBackend(GpuShadow::kSize, GpuShadow::kSize, [](VulkanRendererBackend& backend) { GpuShadow::ExpectAMapNothingWroteOrAnAttachmentNotToBeSampled(backend); });
    }

    TEST(VulkanGpuShadowPixelTest, RendererThreeDCastsTheShadowOfACubeOntoTheFloorAndLeavesTheRestAsItWas) {
        ForEachOffscreenBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](VulkanRendererBackend& backend) { GpuShadow::ExpectRendererThreeDToCastTheShadowOfACube(backend); });
    }

    TEST(VulkanGpuShadowPixelTest, RendererThreeDCastsAShadowUnderALightStraightDown) {
        ForEachOffscreenBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](VulkanRendererBackend& backend) { GpuShadow::ExpectRendererThreeDToCastAShadowStraightDown(backend); });
    }

    TEST(VulkanGpuShadowPixelTest, CascadesShadowTheFloorAsOneMapDoesFromWhicheverTile) {
        ForEachOffscreenBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](VulkanRendererBackend& backend) { GpuShadow::ExpectCascadesToShadowTheFloorAsOneMapDoes(backend); });
    }

    TEST(VulkanGpuShadowPixelTest, AFarCascadeCastsAShadowUpToTheDistanceAndNoneIsSeenPastIt) {
        ForEachOffscreenBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](VulkanRendererBackend& backend) { GpuShadow::ExpectAFarCascadeToShadowUpToTheDistanceAndNoFurther(backend); });
    }

    TEST(VulkanGpuShadowPixelTest, ACasterHighAboveTheViewStillCastsIntoItsCascade) {
        ForEachOffscreenBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](VulkanRendererBackend& backend) { GpuShadow::ExpectACasterHighAboveTheViewToCastIntoItsCascade(backend); });
    }

}  // namespace BECore::Tests
