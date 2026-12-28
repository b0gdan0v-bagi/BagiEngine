#include <Common/GpuCases/GpuTestBackend.h>
#include <Common/GpuEnvironmentCases.h>

namespace BECore::Tests {

    namespace {

        void ForEachEnvironmentBackend(FunctionRef<void(IRenderer&)> body) {
            GpuBackend::ForEach(GpuEnvironment::kSceneWidth, GpuEnvironment::kSceneHeight, body);
        }

    }  // namespace

    TEST(BE_GPU_SUITE(EnvironmentPixelTest), ASurfaceTakesTheIrradianceOfItsNormalTimesTheIntensity) {
        ForEachEnvironmentBackend([](IRenderer& backend) { GpuEnvironment::ExpectASurfaceToTakeTheIrradianceOfItsNormalTimesTheIntensity(backend); });
    }

    TEST(BE_GPU_SUITE(EnvironmentPixelTest), ASmoothMetalReflectsTheSkyAndARoughOneTheBlurredLevel) {
        ForEachEnvironmentBackend([](IRenderer& backend) { GpuEnvironment::ExpectASmoothMetalToReflectTheSkyAndARoughOneTheBlurredLevel(backend); });
    }

    TEST(BE_GPU_SUITE(EnvironmentPixelTest), TheYawTurnsTheSkyAndNotTheDiffuseLightOfAnEvenSky) {
        ForEachEnvironmentBackend([](IRenderer& backend) { GpuEnvironment::ExpectTheYawToTurnTheSkyAndNotTheDiffuseLightOfAnEvenSky(backend); });
    }

    TEST(BE_GPU_SUITE(EnvironmentPixelTest), AnOcclusionMapDimsTheEnvironmentAndKeepsTheEmission) {
        ForEachEnvironmentBackend([](IRenderer& backend) { GpuEnvironment::ExpectAnOcclusionMapToDimTheEnvironmentAndKeepTheEmission(backend); });
    }

    TEST(BE_GPU_SUITE(EnvironmentPixelTest), TheSunsShadowLeavesTheEnvironmentBesideTheShadowMapAndTheMaps) {
        ForEachEnvironmentBackend([](IRenderer& backend) { GpuEnvironment::ExpectTheSunsShadowToLeaveTheEnvironmentBesideTheShadowMapAndTheMaps(backend); });
    }

    TEST(BE_GPU_SUITE(EnvironmentPixelTest), PlainSurfaceAndSkinnedInstancesAreLitByTheEnvironment) {
        ForEachEnvironmentBackend([](IRenderer& backend) { GpuEnvironment::ExpectPlainSurfaceAndSkinnedInstancesToBeLitByTheEnvironment(backend); });
    }

    TEST(BE_GPU_SUITE(EnvironmentPixelTest), FogFollowsTheOpticalDepthAndTheStartDistance) {
        ForEachEnvironmentBackend([](IRenderer& backend) { GpuEnvironment::ExpectFogToFollowTheOpticalDepthAndTheStartDistance(backend); });
    }

    TEST(BE_GPU_SUITE(EnvironmentPixelTest), HeightFogFollowsTheCameraAndTheBaseHeight) {
        ForEachEnvironmentBackend([](IRenderer& backend) { GpuEnvironment::ExpectHeightFogToFollowTheCameraAndTheBaseHeight(backend); });
    }

    TEST(BE_GPU_SUITE(EnvironmentPixelTest), FogLeavesTheAlphaOfATranslucentInstance) {
        ForEachEnvironmentBackend([](IRenderer& backend) { GpuEnvironment::ExpectFogToLeaveTheAlphaOfATranslucentInstance(backend); });
    }

    TEST(BE_GPU_SUITE(EnvironmentPixelTest), TheSkyShowsTheEnvironmentAlongTheViewDirectionOfEachPixel) {
        ForEachEnvironmentBackend([](IRenderer& backend) { GpuEnvironment::ExpectTheSkyToShowTheEnvironmentAlongTheViewDirectionOfEachPixel(backend); });
    }

    TEST(BE_GPU_SUITE(EnvironmentPixelTest), TheYawTurnsTheSkyOfTheBackground) {
        ForEachEnvironmentBackend([](IRenderer& backend) { GpuEnvironment::ExpectTheYawToTurnTheSkyOfTheBackground(backend); });
    }

    TEST(BE_GPU_SUITE(EnvironmentPixelTest), InstancesCoverOrBlendOverTheSky) {
        ForEachEnvironmentBackend([](IRenderer& backend) { GpuEnvironment::ExpectInstancesToCoverOrBlendOverTheSky(backend); });
    }

    TEST(BE_GPU_SUITE(EnvironmentPixelTest), TheSkyStaysUnfoggedWhereTheInstancesFade) {
        ForEachEnvironmentBackend([](IRenderer& backend) { GpuEnvironment::ExpectTheSkyToStayUnfoggedWhereTheInstancesFade(backend); });
    }

    TEST(BE_GPU_SUITE(EnvironmentPixelTest), AnEnvironmentOfNoLightShowsItsSkyAndLeavesTheFlatAmbient) {
        ForEachEnvironmentBackend([](IRenderer& backend) { GpuEnvironment::ExpectAnEnvironmentOfNoLightToShowItsSkyAndLeaveTheFlatAmbient(backend); });
    }

    TEST(BE_GPU_SUITE(EnvironmentPixelTest), TheSkyGoesThroughTheTonemap) {
        ForEachEnvironmentBackend([](IRenderer& backend) { GpuEnvironment::ExpectTheSkyToGoThroughTheTonemap(backend); });
    }

    TEST(BE_GPU_SUITE(EnvironmentPixelTest), TheFirstAndTheLastColumnOfTheSkyBlendAtTheSeam) {
        ForEachEnvironmentBackend([](IRenderer& backend) { GpuEnvironment::ExpectTheFirstAndTheLastColumnOfTheSkyToBlendAtTheSeam(backend); });
    }

    TEST(BE_GPU_SUITE(EnvironmentPixelTest), ABlendIsTheFirstSkyAtZeroTheSecondAtOneAndTheirMixBetween) {
        ForEachEnvironmentBackend([](IRenderer& backend) { GpuEnvironment::ExpectABlendToBeTheFirstSkyAtZeroTheSecondAtOneAndTheirMixBetween(backend); });
    }

    TEST(BE_GPU_SUITE(EnvironmentPixelTest), NoSkyOfABlendBleedsIntoTheOtherAtThePoles) {
        ForEachEnvironmentBackend([](IRenderer& backend) { GpuEnvironment::ExpectNoSkyOfABlendToBleedIntoTheOtherAtThePoles(backend); });
    }

    TEST(BE_GPU_SUITE(EnvironmentPixelTest), TheYawTurnsBothSkiesOfABlend) {
        ForEachEnvironmentBackend([](IRenderer& backend) { GpuEnvironment::ExpectTheYawToTurnBothSkiesOfABlend(backend); });
    }

}  // namespace BECore::Tests
