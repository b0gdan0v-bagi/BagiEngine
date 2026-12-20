#include <Common/GpuParticleCases.h>
#include <CoreVulkan/VulkanRendererBackend.h>
#include <Vulkan/VulkanTestSupport.h>

namespace BECore::Tests {

    namespace {

        void ForEachParticleBackend(FunctionRef<void(VulkanRendererBackend&)> body) {
            ForEachOffscreenBackend(GpuParticle::kWidth, GpuParticle::kHeight, body);
        }

    }  // namespace

    TEST(VulkanGpuParticlePixelTest, ABillboardBlendsItsColourOverTheBackgroundAndStandsUpright) {
        ForEachParticleBackend([](VulkanRendererBackend& backend) { GpuParticle::ExpectABillboardToBlendItsColourOverTheBackgroundAndToStandUpright(backend); });
    }

    TEST(VulkanGpuParticlePixelTest, AnOpaqueMeshHidesTheBillboardsBehindItAndAddAddsLight) {
        ForEachParticleBackend([](VulkanRendererBackend& backend) { GpuParticle::ExpectAnOpaqueMeshToHideTheBillboardsBehindItAndAddToAddLight(backend); });
    }

    TEST(VulkanGpuParticlePixelTest, ABillboardShowsThroughATranslucentMeshAndCoversItFromTheFront) {
        ForEachParticleBackend([](VulkanRendererBackend& backend) { GpuParticle::ExpectABillboardToShowThroughATranslucentMeshAndToCoverItFromTheFront(backend); });
    }

    TEST(VulkanGpuParticlePixelTest, ALitBillboardTakesTheLightOfTheSceneAndAnUnlitOneNot) {
        ForEachParticleBackend([](VulkanRendererBackend& backend) { GpuParticle::ExpectALitBillboardToTakeTheLightOfTheSceneAndAnUnlitOneNot(backend); });
    }

    TEST(VulkanGpuParticlePixelTest, BillboardsFadeIntoTheFogByTheirBlendModes) {
        ForEachParticleBackend([](VulkanRendererBackend& backend) { GpuParticle::ExpectBillboardsToFadeIntoTheFogByTheirBlendModes(backend); });
    }

}  // namespace BECore::Tests
