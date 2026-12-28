#include <Common/GpuCases/GpuTestBackend.h>
#include <Common/GpuParticleCases.h>

namespace BECore::Tests {

    namespace {

        void ForEachParticleBackend(FunctionRef<void(IRenderer&)> body) {
            GpuBackend::ForEach(GpuParticle::kWidth, GpuParticle::kHeight, body);
        }

    }  // namespace

    TEST(BE_GPU_SUITE(ParticlePixelTest), ABillboardBlendsItsColourOverTheBackgroundAndStandsUpright) {
        ForEachParticleBackend([](IRenderer& backend) { GpuParticle::ExpectABillboardToBlendItsColourOverTheBackgroundAndToStandUpright(backend); });
    }

    TEST(BE_GPU_SUITE(ParticlePixelTest), AnOpaqueMeshHidesTheBillboardsBehindItAndAddAddsLight) {
        ForEachParticleBackend([](IRenderer& backend) { GpuParticle::ExpectAnOpaqueMeshToHideTheBillboardsBehindItAndAddToAddLight(backend); });
    }

    TEST(BE_GPU_SUITE(ParticlePixelTest), ABillboardShowsThroughATranslucentMeshAndCoversItFromTheFront) {
        ForEachParticleBackend([](IRenderer& backend) { GpuParticle::ExpectABillboardToShowThroughATranslucentMeshAndToCoverItFromTheFront(backend); });
    }

    TEST(BE_GPU_SUITE(ParticlePixelTest), ALitBillboardTakesTheLightOfTheSceneAndAnUnlitOneNot) {
        ForEachParticleBackend([](IRenderer& backend) { GpuParticle::ExpectALitBillboardToTakeTheLightOfTheSceneAndAnUnlitOneNot(backend); });
    }

    TEST(BE_GPU_SUITE(ParticlePixelTest), BillboardsFadeIntoTheFogByTheirBlendModes) {
        ForEachParticleBackend([](IRenderer& backend) { GpuParticle::ExpectBillboardsToFadeIntoTheFogByTheirBlendModes(backend); });
    }

}  // namespace BECore::Tests
