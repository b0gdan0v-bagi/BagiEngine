#include <Common/GpuParticleCases.h>
#include <WebGpu/WebGpuTestSupport.h>

// The billboards of Renderer3D on the WebGPU backend: the pictures of the other GPU backends

namespace BECore::Tests {

    namespace {

        void WithParticleBackend(FunctionRef<void(WebGpuRendererBackend&)> body) {
            WithWebGpuBackend(GpuParticle::kWidth, GpuParticle::kHeight, body);
        }

    }  // namespace

    TEST(WebGpuParticlePixelTest, ABillboardBlendsItsColourOverTheBackgroundAndStandsUpright) {
        WithParticleBackend([](WebGpuRendererBackend& backend) { GpuParticle::ExpectABillboardToBlendItsColourOverTheBackgroundAndToStandUpright(backend); });
    }

    TEST(WebGpuParticlePixelTest, AnOpaqueMeshHidesTheBillboardsBehindItAndAddAddsLight) {
        WithParticleBackend([](WebGpuRendererBackend& backend) { GpuParticle::ExpectAnOpaqueMeshToHideTheBillboardsBehindItAndAddToAddLight(backend); });
    }

    TEST(WebGpuParticlePixelTest, ABillboardShowsThroughATranslucentMeshAndCoversItFromTheFront) {
        WithParticleBackend([](WebGpuRendererBackend& backend) { GpuParticle::ExpectABillboardToShowThroughATranslucentMeshAndToCoverItFromTheFront(backend); });
    }

    TEST(WebGpuParticlePixelTest, ALitBillboardTakesTheLightOfTheSceneAndAnUnlitOneNot) {
        WithParticleBackend([](WebGpuRendererBackend& backend) { GpuParticle::ExpectALitBillboardToTakeTheLightOfTheSceneAndAnUnlitOneNot(backend); });
    }

    TEST(WebGpuParticlePixelTest, BillboardsFadeIntoTheFogByTheirBlendModes) {
        WithParticleBackend([](WebGpuRendererBackend& backend) { GpuParticle::ExpectBillboardsToFadeIntoTheFogByTheirBlendModes(backend); });
    }

}  // namespace BECore::Tests
