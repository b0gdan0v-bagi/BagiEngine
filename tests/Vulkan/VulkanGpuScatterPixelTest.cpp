#include <Common/GpuScatterCases.h>
#include <CoreVulkan/VulkanRendererBackend.h>
#include <Vulkan/VulkanTestSupport.h>

namespace BECore::Tests {

    TEST(VulkanGpuScatterPixelTest, GroupsAreDrawnFromTheirPartOfTheBufferAndThoseOutOfViewAreLeftOut) {
        ForEachOffscreenBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight,
                                [](VulkanRendererBackend& backend) { GpuScatter::ExpectGroupsToBeDrawnFromTheirPartOfTheBufferAndThoseOutOfViewLeftOut(backend); });
    }

    TEST(VulkanGpuScatterPixelTest, AGroupShadowsTheFloorWithinTheShadowDistanceAlone) {
        ForEachOffscreenBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](VulkanRendererBackend& backend) { GpuScatter::ExpectAGroupToShadowTheFloorWithinTheShadowDistanceAlone(backend); });
    }

    TEST(VulkanGpuScatterPixelTest, ALowerDensityLeavesWhatStaysAsItWasAndZeroDrawsNone) {
        ForEachOffscreenBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight,
                                [](VulkanRendererBackend& backend) { GpuScatter::ExpectALowerDensityToLeaveWhatStaysAsItWasAndZeroToDrawNone(backend); });
    }

    TEST(VulkanGpuScatterPixelTest, GroupsShadowTheFloorWithCascadesFromAboveTheViewToo) {
        ForEachOffscreenBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](VulkanRendererBackend& backend) { GpuScatter::ExpectGroupsToShadowTheFloorWithCascades(backend); });
    }

}  // namespace BECore::Tests
