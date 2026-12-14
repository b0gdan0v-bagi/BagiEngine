#include <Common/Gpu2DMaterialCases.h>
#include <Vulkan/VulkanTestSupport.h>

namespace BECore::Tests {

    TEST(VulkanGpuSpriteMaterialTest, AGameSpriteMaterialDrawsSpritesWithItsShaderAndValues) {
        ForEachOffscreenBackend(GpuPass::kWidth, GpuPass::kHeight, [](VulkanRendererBackend& backend) { Gpu2DMaterial::ExpectAGameSpriteMaterialToDraw(backend); });
    }

}  // namespace BECore::Tests
