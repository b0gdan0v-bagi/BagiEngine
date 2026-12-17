#include <Common/GpuBloomCases.h>
#include <CoreVulkan/VulkanRendererBackend.h>
#include <Vulkan/VulkanTestSupport.h>

namespace BECore::Tests {

    TEST(VulkanGpuBloomPixelTest, TheHaloLiesAroundTheQuadOnly) {
        ForEachOffscreenBackend(GpuHdr::kWidth, GpuHdr::kHeight, [](VulkanRendererBackend& backend) { GpuBloom::ExpectTheHaloToLieAroundTheQuadOnly(backend); });
    }

    TEST(VulkanGpuBloomPixelTest, TheHaloFallsOffAndFollowsTheStrength) {
        ForEachOffscreenBackend(GpuHdr::kWidth, GpuHdr::kHeight, [](VulkanRendererBackend& backend) { GpuBloom::ExpectTheHaloToFallOffAndToFollowTheStrength(backend); });
    }

    TEST(VulkanGpuBloomPixelTest, AThresholdAboveTheSceneLeavesThePictureAsItIs) {
        ForEachOffscreenBackend(GpuHdr::kWidth, GpuHdr::kHeight, [](VulkanRendererBackend& backend) { GpuBloom::ExpectAThresholdAboveTheSceneToLeaveThePictureAsItIs(backend); });
    }

    TEST(VulkanGpuBloomPixelTest, TheLevelCountChangesTheReachNotTheValidity) {
        ForEachOffscreenBackend(GpuHdr::kWidth, GpuHdr::kHeight, [](VulkanRendererBackend& backend) { GpuBloom::ExpectTheLevelCountToChangeTheReachNotTheValidity(backend); });
    }

}  // namespace BECore::Tests
