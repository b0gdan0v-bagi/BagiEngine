#include <Common/Gpu2DMaterialCases.h>
#include <SdlGpu/SdlGpuTestSupport.h>

namespace BECore::Tests {

    TEST(SdlGpuSpriteMaterialTest, AGameSpriteMaterialDrawsSpritesWithItsShaderAndValues) {
        ForEachSdlGpuBackend(GpuPass::kWidth, GpuPass::kHeight, [](SdlGpuRendererBackend& backend, SdlGpuDriver) { Gpu2DMaterial::ExpectAGameSpriteMaterialToDraw(backend); });
    }

}  // namespace BECore::Tests
