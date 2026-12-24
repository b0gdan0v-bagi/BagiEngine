#include <Common/GpuScaleCases.h>
#include <CoreVulkan/VulkanRendererBackend.h>
#include <Vulkan/VulkanTestSupport.h>

namespace BECore::Tests {

    TEST(VulkanGpuScalePixelTest, AScaledPictureStandsWhereTheWholeOneDoes) {
        ForEachOffscreenBackend(GpuHdr::kWidth, GpuHdr::kHeight, [](VulkanRendererBackend& backend) { GpuScale::ExpectAScaledPictureWhereTheWholeOneIs(backend); });
    }

    TEST(VulkanGpuScalePixelTest, TheScaledPostChainStandsWhereTheWholeOneDoes) {
        ForEachOffscreenBackend(GpuHdr::kWidth, GpuHdr::kHeight, [](VulkanRendererBackend& backend) { GpuScale::ExpectAScaledPostChainWhereTheWholeOneIs(backend); });
    }

    TEST(VulkanGpuScalePixelTest, TheTwoDStaysSharpOverAScaledPicture) {
        ForEachOffscreenBackend(GpuHdr::kWidth, GpuHdr::kHeight, [](VulkanRendererBackend& backend) { GpuScale::ExpectTheTwoDToStaySharpOverAScaledPicture(backend); });
    }

    TEST(VulkanGpuScalePixelTest, AScaledPictureFillsABoundTarget) {
        ForEachOffscreenBackend(GpuHdr::kWidth, GpuHdr::kHeight, [](VulkanRendererBackend& backend) { GpuScale::ExpectAScaledPictureInABoundTarget(backend); });
    }

}  // namespace BECore::Tests
