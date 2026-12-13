#include <Common/GpuMaterialCases.h>
#include <SdlGpu/SdlGpuTestSupport.h>

namespace BECore::Tests {

    TEST(SdlGpuMaterialTest, AGameMaterialDrawsWithItsShaderAndValues) {
        ForEachSdlGpuBackend(GpuPass::kWidth, GpuPass::kHeight, [](SdlGpuRendererBackend& backend, SdlGpuDriver) { GpuMaterial::ExpectAGameMaterialToDraw(backend); });
    }

}  // namespace BECore::Tests
