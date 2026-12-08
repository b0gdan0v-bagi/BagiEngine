#include <Common/GpuSurfaceCases.h>
#include <WebGl/WebGlTestSupport.h>

// The surface shaders on the WebGL backend, whose tangents come from screen derivatives: the pictures of the other GPU backends

namespace BECore::Tests {

    namespace {

        void WithPassBackend(FunctionRef<void(WebGlRendererBackend& backend)> body) {
            WithWebGlBackend(GpuPass::kWidth, GpuPass::kHeight, body);
        }

    }  // namespace

    TEST(WebGlSurfaceTest, ANormalMapLeansTheSurfaceAlongItsUvs) {
        WithPassBackend([](WebGlRendererBackend& backend) { GpuPass::ExpectANormalMapToLeanTheSurfaceAlongItsUvs(backend); });
    }

    TEST(WebGlSurfaceTest, ACutoutDropsWhatLiesUnderTheCutoff) {
        WithPassBackend([](WebGlRendererBackend& backend) { GpuPass::ExpectACutoutToDropWhatLiesUnderTheCutoff(backend); });
    }

    TEST(WebGlSurfaceTest, ABackFaceIsLitFromItsOwnSide) {
        WithPassBackend([](WebGlRendererBackend& backend) { GpuPass::ExpectABackFaceToBeLitFromItsOwnSide(backend); });
    }

    TEST(WebGlSurfaceTest, RendererThreeDDrawsPlainAndSurfaceMaterialsInOneShadowedPass) {
        WithPassBackend([](WebGlRendererBackend& backend) { GpuPass::ExpectRendererThreeDToDrawPlainAndSurfaceMaterialsInOneShadowedPass(backend); });
    }

}  // namespace BECore::Tests
