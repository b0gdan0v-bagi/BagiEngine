#include <Common/GpuGameShaderCases.h>
#include <Common/GpuShaderReloadCases.h>
#include <SdlGpu/SdlGpuTestSupport.h>

namespace BECore::Tests {

    TEST(SdlGpuGameShaderTest, AGameShaderOfItsOwnLayerDraws) {
        ForEachSdlGpuBackend(GpuPass::kWidth, GpuPass::kHeight, [](SdlGpuRendererBackend& backend, SdlGpuDriver) { GpuGameShader::ExpectAGameShaderToDraw(backend); });
    }

    TEST(SdlGpuGameShaderTest, AShaderNoLayerHasIsRefusedByName) {
        ForEachSdlGpuBackend(GpuPass::kWidth, GpuPass::kHeight, [](SdlGpuRendererBackend& backend, SdlGpuDriver) { GpuGameShader::ExpectAMissingShaderToBeRefusedByName(backend); });
    }

    TEST(SdlGpuGameShaderTest, AShaderOfTheEngineRewrittenWhileRunningIsDrawnAtOnce) {
        ForEachSdlGpuBackend(GpuPass::kWidth, GpuPass::kHeight, [](SdlGpuRendererBackend& backend, SdlGpuDriver) { GpuShaderReload::ExpectARewrittenShaderOfTheEngineToBeDrawn(backend); });
    }

}  // namespace BECore::Tests
