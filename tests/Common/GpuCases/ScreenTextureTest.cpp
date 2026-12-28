#include <Common/GpuCases/GpuTestBackend.h>
#include <Common/GpuScreenTextureCases.h>

// The screen texture slot: the pictures every GPU backend must give

namespace BECore::Tests {

    TEST(BE_GPU_SUITE(ScreenTextureTest), ShowsBesideSevenNumberedSlots) {
        if (!GpuBackend::CompilesShaders()) {
            GTEST_SKIP() << GpuBackend::kNoShaderCompilerMessage;
        }
        GpuBackend::ForEach(GpuPass::kWidth, GpuPass::kHeight, [](IRenderer& backend) { GpuScreenTexture::ExpectTheScreenTextureToDrawBesideSevenNumbered(backend); });
    }

    TEST(BE_GPU_SUITE(ScreenTextureTest), ShowsAResizedTargetFromFrameToFrame) {
        if (!GpuBackend::CompilesShaders()) {
            GTEST_SKIP() << GpuBackend::kNoShaderCompilerMessage;
        }
        GpuBackend::ForEach(GpuPass::kWidth, GpuPass::kHeight, [](IRenderer& backend) { GpuScreenTexture::ExpectAResizedScreenTargetToShow(backend); });
    }

    TEST(BE_GPU_SUITE(ScreenTextureTest), ReadsADepthTexture) {
        if (!GpuBackend::CompilesShaders()) {
            GTEST_SKIP() << GpuBackend::kNoShaderCompilerMessage;
        }
        GpuBackend::ForEach(GpuPass::kWidth, GpuPass::kHeight, [](IRenderer& backend) { GpuScreenTexture::ExpectADepthTextureInTheScreenSlotToBeRead(backend); });
    }

    TEST(BE_GPU_SUITE(ScreenTextureTest), DrawsBesideFrameStorageAndAlone) {
        if (!GpuBackend::CompilesShaders()) {
            GTEST_SKIP() << GpuBackend::kNoShaderCompilerMessage;
        }
        GpuBackend::ForEach(GpuPass::kWidth, GpuPass::kHeight, [](IRenderer& backend) { GpuScreenTexture::ExpectTheScreenTextureBesideStorageAndAlone(backend); });
    }

}  // namespace BECore::Tests
