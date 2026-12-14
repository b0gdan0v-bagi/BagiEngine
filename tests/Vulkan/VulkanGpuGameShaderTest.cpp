#include <Common/GpuGameShaderCases.h>
#include <CoreVulkan/VulkanRendererBackend.h>
#include <Vulkan/VulkanTestSupport.h>

namespace BECore::Tests {

    TEST(VulkanGpuGameShaderTest, AGameShaderOfItsOwnLayerDraws) {
        ForEachOffscreenBackend(GpuPass::kWidth, GpuPass::kHeight, [](VulkanRendererBackend& backend) { GpuGameShader::ExpectAGameShaderToDraw(backend); });
    }

    TEST(VulkanGpuGameShaderTest, AShaderNoLayerHasIsRefusedByName) {
        ForEachOffscreenBackend(GpuPass::kWidth, GpuPass::kHeight, [](VulkanRendererBackend& backend) { GpuGameShader::ExpectAMissingShaderToBeRefusedByName(backend); });
    }

}  // namespace BECore::Tests
