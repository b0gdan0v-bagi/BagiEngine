#include <Common/Gpu2DMaterialCases.h>
#include <SdlGpu/SdlGpuTestSupport.h>

namespace BECore::Tests {

    TEST(SdlGpuSpriteMaterialTest, AGameSpriteMaterialDrawsSpritesWithItsShaderAndValues) {
        ForEachSdlGpuBackend(GpuPass::kWidth, GpuPass::kHeight, [](SdlGpuRendererBackend& backend, SdlGpuDriver) { Gpu2DMaterial::ExpectAGameSpriteMaterialToDraw(backend); });
    }

    TEST(SdlGpuSpriteMaterialTest, TheStockSpriteMaterialsDrawWhatTheyAreNamedFor) {
        ForEachSdlGpuBackend(GpuPass::kWidth, GpuPass::kHeight, [](SdlGpuRendererBackend& backend, SdlGpuDriver) { StockSpriteMaterial::ExpectTheStockSpriteMaterialsToDraw(backend); });
    }

}  // namespace BECore::Tests
