#include <Common/GpuCases/GpuTestBackend.h>
#include <Common/GpuGameShaderCases.h>
#include <Common/GpuShaderReloadCases.h>

// Shaders of a game's own layer and reloading: what every GPU backend must do

namespace BECore::Tests {

    TEST(BE_GPU_SUITE(GameShaderTest), AGameShaderOfItsOwnLayerDraws) {
        if (!GpuBackend::CompilesShaders()) {
            GTEST_SKIP() << GpuBackend::kNoShaderCompilerMessage;
        }
        GpuBackend::ForEach(GpuPass::kWidth, GpuPass::kHeight, [](IRenderer& backend) { GpuGameShader::ExpectAGameShaderToDraw(backend); });
    }

    TEST(BE_GPU_SUITE(GameShaderTest), AShaderNoLayerHasIsRefusedByName) {
        GpuBackend::ForEach(GpuPass::kWidth, GpuPass::kHeight, [](IRenderer& backend) { GpuGameShader::ExpectAMissingShaderToBeRefusedByName(backend); });
    }

    TEST(BE_GPU_SUITE(GameShaderTest), AShaderOfTheEngineRewrittenWhileRunningIsDrawnAtOnce) {
        if (!GpuBackend::CompilesShaders()) {
            GTEST_SKIP() << GpuBackend::kNoShaderCompilerMessage;
        }
        GpuBackend::ForEach(GpuPass::kWidth, GpuPass::kHeight, [](IRenderer& backend) { GpuShaderReload::ExpectARewrittenShaderOfTheEngineToBeDrawn(backend); });
    }

}  // namespace BECore::Tests
