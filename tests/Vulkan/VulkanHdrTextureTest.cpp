#include <Common/GpuEnvironmentCases.h>
#include <CoreVulkan/VulkanRendererBackend.h>
#include <Vulkan/VulkanTestSupport.h>

namespace BECore::Tests {

    TEST(VulkanHdrTextureTest, AHalfFloatTextureKeepsItsValuesAboveOneAndItsRowOrder) {
        ForEachOffscreenBackend(GpuPass::kWidth, GpuPass::kHeight, [](VulkanRendererBackend& backend) { GpuEnvironment::ExpectAHdrTextureToKeepItsValuesAndDrawAsGiven(backend); });
    }

    TEST(VulkanHdrTextureTest, AnImageThatCannotBeATextureMakesNone) {
        ForEachOffscreenBackend(GpuPass::kWidth, GpuPass::kHeight, [](VulkanRendererBackend& backend) { GpuEnvironment::ExpectABadHdrImageToBeRefused(backend); });
    }

}  // namespace BECore::Tests
