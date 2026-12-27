#include <Common/GpuEnvironmentCases.h>
#include <CoreVulkan/VulkanRendererBackend.h>
#include <Vulkan/VulkanTestSupport.h>

namespace BECore::Tests {

    namespace {

        void ForEachEnvironmentBackend(FunctionRef<void(VulkanRendererBackend&)> body) {
            ForEachOffscreenBackend(GpuEnvironment::kSceneWidth, GpuEnvironment::kSceneHeight, body);
        }

    }  // namespace

    TEST(VulkanGpuEnvironmentPixelTest, ASurfaceTakesTheIrradianceOfItsNormalTimesTheIntensity) {
        ForEachEnvironmentBackend([](VulkanRendererBackend& backend) { GpuEnvironment::ExpectASurfaceToTakeTheIrradianceOfItsNormalTimesTheIntensity(backend); });
    }

    TEST(VulkanGpuEnvironmentPixelTest, ASmoothMetalReflectsTheSkyAndARoughOneTheBlurredLevel) {
        ForEachEnvironmentBackend([](VulkanRendererBackend& backend) { GpuEnvironment::ExpectASmoothMetalToReflectTheSkyAndARoughOneTheBlurredLevel(backend); });
    }

    TEST(VulkanGpuEnvironmentPixelTest, TheYawTurnsTheSkyAndNotTheDiffuseLightOfAnEvenSky) {
        ForEachEnvironmentBackend([](VulkanRendererBackend& backend) { GpuEnvironment::ExpectTheYawToTurnTheSkyAndNotTheDiffuseLightOfAnEvenSky(backend); });
    }

    TEST(VulkanGpuEnvironmentPixelTest, AnOcclusionMapDimsTheEnvironmentAndKeepsTheEmission) {
        ForEachEnvironmentBackend([](VulkanRendererBackend& backend) { GpuEnvironment::ExpectAnOcclusionMapToDimTheEnvironmentAndKeepTheEmission(backend); });
    }

    TEST(VulkanGpuEnvironmentPixelTest, TheSunsShadowLeavesTheEnvironmentBesideTheShadowMapAndTheMaps) {
        ForEachEnvironmentBackend([](VulkanRendererBackend& backend) { GpuEnvironment::ExpectTheSunsShadowToLeaveTheEnvironmentBesideTheShadowMapAndTheMaps(backend); });
    }

    TEST(VulkanGpuEnvironmentPixelTest, PlainSurfaceAndSkinnedInstancesAreLitByTheEnvironment) {
        ForEachEnvironmentBackend([](VulkanRendererBackend& backend) { GpuEnvironment::ExpectPlainSurfaceAndSkinnedInstancesToBeLitByTheEnvironment(backend); });
    }

    TEST(VulkanGpuEnvironmentPixelTest, FogFollowsTheOpticalDepthAndTheStartDistance) {
        ForEachEnvironmentBackend([](VulkanRendererBackend& backend) { GpuEnvironment::ExpectFogToFollowTheOpticalDepthAndTheStartDistance(backend); });
    }

    TEST(VulkanGpuEnvironmentPixelTest, HeightFogFollowsTheCameraAndTheBaseHeight) {
        ForEachEnvironmentBackend([](VulkanRendererBackend& backend) { GpuEnvironment::ExpectHeightFogToFollowTheCameraAndTheBaseHeight(backend); });
    }

    TEST(VulkanGpuEnvironmentPixelTest, FogLeavesTheAlphaOfATranslucentInstance) {
        ForEachEnvironmentBackend([](VulkanRendererBackend& backend) { GpuEnvironment::ExpectFogToLeaveTheAlphaOfATranslucentInstance(backend); });
    }

    TEST(VulkanGpuEnvironmentPixelTest, TheSkyShowsTheEnvironmentAlongTheViewDirectionOfEachPixel) {
        ForEachEnvironmentBackend([](VulkanRendererBackend& backend) { GpuEnvironment::ExpectTheSkyToShowTheEnvironmentAlongTheViewDirectionOfEachPixel(backend); });
    }

    TEST(VulkanGpuEnvironmentPixelTest, TheYawTurnsTheSkyOfTheBackground) {
        ForEachEnvironmentBackend([](VulkanRendererBackend& backend) { GpuEnvironment::ExpectTheYawToTurnTheSkyOfTheBackground(backend); });
    }

    TEST(VulkanGpuEnvironmentPixelTest, InstancesCoverOrBlendOverTheSky) {
        ForEachEnvironmentBackend([](VulkanRendererBackend& backend) { GpuEnvironment::ExpectInstancesToCoverOrBlendOverTheSky(backend); });
    }

    TEST(VulkanGpuEnvironmentPixelTest, TheSkyStaysUnfoggedWhereTheInstancesFade) {
        ForEachEnvironmentBackend([](VulkanRendererBackend& backend) { GpuEnvironment::ExpectTheSkyToStayUnfoggedWhereTheInstancesFade(backend); });
    }

    TEST(VulkanGpuEnvironmentPixelTest, AnEnvironmentOfNoLightShowsItsSkyAndLeavesTheFlatAmbient) {
        ForEachEnvironmentBackend([](VulkanRendererBackend& backend) { GpuEnvironment::ExpectAnEnvironmentOfNoLightToShowItsSkyAndLeaveTheFlatAmbient(backend); });
    }

    TEST(VulkanGpuEnvironmentPixelTest, TheSkyGoesThroughTheTonemap) {
        ForEachEnvironmentBackend([](VulkanRendererBackend& backend) { GpuEnvironment::ExpectTheSkyToGoThroughTheTonemap(backend); });
    }

    TEST(VulkanGpuEnvironmentPixelTest, TheFirstAndTheLastColumnOfTheSkyBlendAtTheSeam) {
        ForEachEnvironmentBackend([](VulkanRendererBackend& backend) { GpuEnvironment::ExpectTheFirstAndTheLastColumnOfTheSkyToBlendAtTheSeam(backend); });
    }

    TEST(VulkanGpuEnvironmentPixelTest, ABlendIsTheFirstSkyAtZeroTheSecondAtOneAndTheirMixBetween) {
        ForEachEnvironmentBackend([](VulkanRendererBackend& backend) { GpuEnvironment::ExpectABlendToBeTheFirstSkyAtZeroTheSecondAtOneAndTheirMixBetween(backend); });
    }

    TEST(VulkanGpuEnvironmentPixelTest, NoSkyOfABlendBleedsIntoTheOtherAtThePoles) {
        ForEachEnvironmentBackend([](VulkanRendererBackend& backend) { GpuEnvironment::ExpectNoSkyOfABlendToBleedIntoTheOtherAtThePoles(backend); });
    }

    TEST(VulkanGpuEnvironmentPixelTest, TheYawTurnsBothSkiesOfABlend) {
        ForEachEnvironmentBackend([](VulkanRendererBackend& backend) { GpuEnvironment::ExpectTheYawToTurnBothSkiesOfABlend(backend); });
    }

}  // namespace BECore::Tests
