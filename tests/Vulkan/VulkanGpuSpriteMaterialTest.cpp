#include <Common/Gpu2DMaterialCases.h>
#include <Vulkan/VulkanTestSupport.h>

namespace BECore::Tests {

    TEST(VulkanGpuSpriteMaterialTest, AGameSpriteMaterialDrawsSpritesWithItsShaderAndValues) {
        ForEachOffscreenBackend(GpuPass::kWidth, GpuPass::kHeight, [](VulkanRendererBackend& backend) { Gpu2DMaterial::ExpectAGameSpriteMaterialToDraw(backend); });
    }

    TEST(VulkanGpuSpriteMaterialTest, TheStockSpriteMaterialsDrawWhatTheyAreNamedFor) {
        ForEachOffscreenBackend(GpuPass::kWidth, GpuPass::kHeight, [](VulkanRendererBackend& backend) { StockSpriteMaterial::ExpectTheStockSpriteMaterialsToDraw(backend); });
    }

}  // namespace BECore::Tests
