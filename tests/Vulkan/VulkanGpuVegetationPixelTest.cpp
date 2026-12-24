#include <Common/GpuVegetationCases.h>
#include <CoreVulkan/VulkanRendererBackend.h>
#include <Vulkan/VulkanTestSupport.h>

namespace BECore::Tests {

    TEST(VulkanGpuVegetationPixelTest, ACutoutShadowsTheFloorWhereItIsOpaqueAlone) {
        ForEachOffscreenBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](VulkanRendererBackend& backend) { GpuVegetation::ExpectACutoutToCastACutOutShadow(backend); });
    }

    TEST(VulkanGpuVegetationPixelTest, ALeafPassesTheSunThroughFromBehind) {
        ForEachOffscreenBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](VulkanRendererBackend& backend) { GpuVegetation::ExpectALeafToPassTheSunThrough(backend); });
    }

    TEST(VulkanGpuVegetationPixelTest, TheWindBendsAPostAndItsShadowFromItsRoot) {
        ForEachOffscreenBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](VulkanRendererBackend& backend) { GpuVegetation::ExpectTheWindToBendAPostAndItsShadow(backend); });
    }

    TEST(VulkanGpuVegetationPixelTest, TwoCopiesSwayEachByItsOwnPhase) {
        ForEachOffscreenBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](VulkanRendererBackend& backend) { GpuVegetation::ExpectTwoPhasesToLeanUnalike(backend); });
    }

}  // namespace BECore::Tests
