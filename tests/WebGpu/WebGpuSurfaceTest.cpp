#include <Common/GpuSurfaceCases.h>
#include <WebGpu/WebGpuTestSupport.h>

// The surface shaders on the WebGPU backend: the pictures of the other GPU backends

namespace BECore::Tests {

    namespace {

        void WithPassBackend(FunctionRef<void(WebGpuRendererBackend& backend)> body) {
            WithWebGpuBackend(GpuPass::kWidth, GpuPass::kHeight, body);
        }

    }  // namespace

    TEST(WebGpuSurfaceTest, ANormalMapLeansTheSurfaceAlongItsUvs) {
        WithPassBackend([](WebGpuRendererBackend& backend) { GpuPass::ExpectANormalMapToLeanTheSurfaceAlongItsUvs(backend); });
    }

    TEST(WebGpuSurfaceTest, ACutoutDropsWhatLiesUnderTheCutoff) {
        WithPassBackend([](WebGpuRendererBackend& backend) { GpuPass::ExpectACutoutToDropWhatLiesUnderTheCutoff(backend); });
    }

    TEST(WebGpuSurfaceTest, ABackFaceIsLitFromItsOwnSide) {
        WithPassBackend([](WebGpuRendererBackend& backend) { GpuPass::ExpectABackFaceToBeLitFromItsOwnSide(backend); });
    }

    TEST(WebGpuSurfaceTest, RendererThreeDDrawsPlainAndSurfaceMaterialsInOneShadowedPass) {
        WithPassBackend([](WebGpuRendererBackend& backend) { GpuPass::ExpectRendererThreeDToDrawPlainAndSurfaceMaterialsInOneShadowedPass(backend); });
    }

}  // namespace BECore::Tests
