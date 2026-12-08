#include <Common/GpuSurfaceCases.h>
#include <SdlGpu/SdlGpuTestSupport.h>

namespace BECore::Tests {

    TEST(SdlGpuSurfaceTest, ANormalMapLeansTheSurfaceAlongItsUvs) {
        ForEachSdlGpuBackend(GpuPass::kWidth, GpuPass::kHeight, [](SdlGpuRendererBackend& backend, SdlGpuDriver) { GpuPass::ExpectANormalMapToLeanTheSurfaceAlongItsUvs(backend); });
    }

    TEST(SdlGpuSurfaceTest, ACutoutDropsWhatLiesUnderTheCutoff) {
        ForEachSdlGpuBackend(GpuPass::kWidth, GpuPass::kHeight, [](SdlGpuRendererBackend& backend, SdlGpuDriver) { GpuPass::ExpectACutoutToDropWhatLiesUnderTheCutoff(backend); });
    }

    TEST(SdlGpuSurfaceTest, ABackFaceIsLitFromItsOwnSide) {
        ForEachSdlGpuBackend(GpuPass::kWidth, GpuPass::kHeight, [](SdlGpuRendererBackend& backend, SdlGpuDriver) { GpuPass::ExpectABackFaceToBeLitFromItsOwnSide(backend); });
    }

    TEST(SdlGpuSurfaceTest, RendererThreeDDrawsPlainAndSurfaceMaterialsInOneShadowedPass) {
        ForEachSdlGpuBackend(GpuPass::kWidth, GpuPass::kHeight,
                             [](SdlGpuRendererBackend& backend, SdlGpuDriver) { GpuPass::ExpectRendererThreeDToDrawPlainAndSurfaceMaterialsInOneShadowedPass(backend); });
    }

}  // namespace BECore::Tests
