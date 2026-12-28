#include <Common/GpuCases/GpuTestBackend.h>
#include <Common/GpuSurfaceCases.h>

// On WebGL the tangents of the surface shaders come from screen derivatives

namespace BECore::Tests {

    TEST(BE_GPU_SUITE(SurfaceTest), ANormalMapLeansTheSurfaceAlongItsUvs) {
        GpuBackend::ForEach(GpuPass::kWidth, GpuPass::kHeight, [](IRenderer& backend) { GpuPass::ExpectANormalMapToLeanTheSurfaceAlongItsUvs(backend); });
    }

    TEST(BE_GPU_SUITE(SurfaceTest), ACutoutDropsWhatLiesUnderTheCutoff) {
        GpuBackend::ForEach(GpuPass::kWidth, GpuPass::kHeight, [](IRenderer& backend) { GpuPass::ExpectACutoutToDropWhatLiesUnderTheCutoff(backend); });
    }

    TEST(BE_GPU_SUITE(SurfaceTest), ABackFaceIsLitFromItsOwnSide) {
        GpuBackend::ForEach(GpuPass::kWidth, GpuPass::kHeight, [](IRenderer& backend) { GpuPass::ExpectABackFaceToBeLitFromItsOwnSide(backend); });
    }

    TEST(BE_GPU_SUITE(SurfaceTest), RendererThreeDDrawsPlainAndSurfaceMaterialsInOneShadowedPass) {
        GpuBackend::ForEach(GpuPass::kWidth, GpuPass::kHeight, [](IRenderer& backend) { GpuPass::ExpectRendererThreeDToDrawPlainAndSurfaceMaterialsInOneShadowedPass(backend); });
    }

}  // namespace BECore::Tests
