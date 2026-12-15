#include <Common/GpuLdrCases.h>
#include <CoreVulkan/VulkanRendererBackend.h>
#include <Vulkan/VulkanTestSupport.h>

namespace BECore::Tests {

    TEST(VulkanGpuLdrPixelTest, FxaaSmoothsTheEdgesOnly) {
        ForEachOffscreenBackend(GpuHdr::kWidth, GpuHdr::kHeight, [](VulkanRendererBackend& backend) { GpuLdr::ExpectFxaaToSmoothTheEdgesOnly(backend); });
    }

    TEST(VulkanGpuLdrPixelTest, ATableMapsTheColours) {
        ForEachOffscreenBackend(GpuHdr::kWidth, GpuHdr::kHeight, [](VulkanRendererBackend& backend) { GpuLdr::ExpectATableToMapTheColours(backend); });
    }

    TEST(VulkanGpuLdrPixelTest, TheVignetteDarkensTheCorners) {
        ForEachOffscreenBackend(GpuHdr::kWidth, GpuHdr::kHeight, [](VulkanRendererBackend& backend) { GpuLdr::ExpectTheVignetteToDarkenTheCorners(backend); });
    }

    TEST(VulkanGpuLdrPixelTest, AllTheStepsDrawTogether) {
        ForEachOffscreenBackend(GpuHdr::kWidth, GpuHdr::kHeight, [](VulkanRendererBackend& backend) { GpuLdr::ExpectAllTheStepsToDrawTogether(backend); });
    }

    TEST(VulkanGpuLdrPixelTest, AStepTurnedOffLeavesNoTrace) {
        ForEachOffscreenBackend(GpuHdr::kWidth, GpuHdr::kHeight, [](VulkanRendererBackend& backend) { GpuLdr::ExpectAStepTurnedOffToLeaveNoTrace(backend); });
    }

}  // namespace BECore::Tests
