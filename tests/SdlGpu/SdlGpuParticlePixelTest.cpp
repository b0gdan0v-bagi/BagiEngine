#include <Common/GpuParticleCases.h>
#include <SdlGpu/SdlGpuTestSupport.h>

namespace BECore::Tests {

    namespace {

        void ForEachParticleBackend(FunctionRef<void(SdlGpuRendererBackend&)> body) {
            ForEachSdlGpuBackend(GpuParticle::kWidth, GpuParticle::kHeight, [&body](SdlGpuRendererBackend& backend, SdlGpuDriver) { body(backend); });
        }

    }  // namespace

    TEST(SdlGpuParticlePixelTest, ABillboardBlendsItsColourOverTheBackgroundAndStandsUpright) {
        ForEachParticleBackend([](SdlGpuRendererBackend& backend) { GpuParticle::ExpectABillboardToBlendItsColourOverTheBackgroundAndToStandUpright(backend); });
    }

    TEST(SdlGpuParticlePixelTest, AnOpaqueMeshHidesTheBillboardsBehindItAndAddAddsLight) {
        ForEachParticleBackend([](SdlGpuRendererBackend& backend) { GpuParticle::ExpectAnOpaqueMeshToHideTheBillboardsBehindItAndAddToAddLight(backend); });
    }

    TEST(SdlGpuParticlePixelTest, ABillboardShowsThroughATranslucentMeshAndCoversItFromTheFront) {
        ForEachParticleBackend([](SdlGpuRendererBackend& backend) { GpuParticle::ExpectABillboardToShowThroughATranslucentMeshAndToCoverItFromTheFront(backend); });
    }

    TEST(SdlGpuParticlePixelTest, ALitBillboardTakesTheLightOfTheSceneAndAnUnlitOneNot) {
        ForEachParticleBackend([](SdlGpuRendererBackend& backend) { GpuParticle::ExpectALitBillboardToTakeTheLightOfTheSceneAndAnUnlitOneNot(backend); });
    }

    TEST(SdlGpuParticlePixelTest, BillboardsFadeIntoTheFogByTheirBlendModes) {
        ForEachParticleBackend([](SdlGpuRendererBackend& backend) { GpuParticle::ExpectBillboardsToFadeIntoTheFogByTheirBlendModes(backend); });
    }

}  // namespace BECore::Tests
