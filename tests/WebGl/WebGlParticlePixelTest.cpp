#include <Common/GpuParticleCases.h>
#include <WebGl/WebGlTestSupport.h>

// The billboards of Renderer3D on the WebGL backend: the pictures of the other GPU backends

namespace BECore::Tests {

    namespace {

        void WithParticleBackend(FunctionRef<void(WebGlRendererBackend&)> body) {
            WithWebGlBackend(GpuParticle::kWidth, GpuParticle::kHeight, body);
        }

    }  // namespace

    TEST(WebGlParticlePixelTest, ABillboardBlendsItsColourOverTheBackgroundAndStandsUpright) {
        WithParticleBackend([](WebGlRendererBackend& backend) { GpuParticle::ExpectABillboardToBlendItsColourOverTheBackgroundAndToStandUpright(backend); });
    }

    TEST(WebGlParticlePixelTest, AnOpaqueMeshHidesTheBillboardsBehindItAndAddAddsLight) {
        WithParticleBackend([](WebGlRendererBackend& backend) { GpuParticle::ExpectAnOpaqueMeshToHideTheBillboardsBehindItAndAddToAddLight(backend); });
    }

    TEST(WebGlParticlePixelTest, ABillboardShowsThroughATranslucentMeshAndCoversItFromTheFront) {
        WithParticleBackend([](WebGlRendererBackend& backend) { GpuParticle::ExpectABillboardToShowThroughATranslucentMeshAndToCoverItFromTheFront(backend); });
    }

    TEST(WebGlParticlePixelTest, ALitBillboardTakesTheLightOfTheSceneAndAnUnlitOneNot) {
        WithParticleBackend([](WebGlRendererBackend& backend) { GpuParticle::ExpectALitBillboardToTakeTheLightOfTheSceneAndAnUnlitOneNot(backend); });
    }

    TEST(WebGlParticlePixelTest, BillboardsFadeIntoTheFogByTheirBlendModes) {
        WithParticleBackend([](WebGlRendererBackend& backend) { GpuParticle::ExpectBillboardsToFadeIntoTheFogByTheirBlendModes(backend); });
    }

}  // namespace BECore::Tests
