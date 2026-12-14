#include <Common/GpuMaterialCases.h>
#include <Vulkan/VulkanTestSupport.h>

namespace BECore::Tests {

    TEST(VulkanGpuMaterialTest, AGameMaterialDrawsWithItsShaderAndValues) {
        ForEachOffscreenBackend(GpuPass::kWidth, GpuPass::kHeight, [](VulkanRendererBackend& backend) { GpuMaterial::ExpectAGameMaterialToDraw(backend); });
    }

}  // namespace BECore::Tests
