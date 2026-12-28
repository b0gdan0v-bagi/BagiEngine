#include <Common/GpuEnvironmentCases.h>
#include <SdlGpu/SdlGpuTestSupport.h>

namespace BECore::Tests {

    namespace {

        void ForEachEnvironmentBackend(FunctionRef<void(SdlGpuRendererBackend&)> body) {
            ForEachSdlGpuBackend(GpuEnvironment::kSceneWidth, GpuEnvironment::kSceneHeight, [&body](SdlGpuRendererBackend& backend, SdlGpuDriver) { body(backend); });
        }

    }  // namespace

    TEST(SdlGpuEnvironmentPixelTest, ASurfaceTakesTheIrradianceOfItsNormalTimesTheIntensity) {
        ForEachEnvironmentBackend([](SdlGpuRendererBackend& backend) { GpuEnvironment::ExpectASurfaceToTakeTheIrradianceOfItsNormalTimesTheIntensity(backend); });
    }

    TEST(SdlGpuEnvironmentPixelTest, ASmoothMetalReflectsTheSkyAndARoughOneTheBlurredLevel) {
        ForEachEnvironmentBackend([](SdlGpuRendererBackend& backend) { GpuEnvironment::ExpectASmoothMetalToReflectTheSkyAndARoughOneTheBlurredLevel(backend); });
    }

    TEST(SdlGpuEnvironmentPixelTest, TheYawTurnsTheSkyAndNotTheDiffuseLightOfAnEvenSky) {
        ForEachEnvironmentBackend([](SdlGpuRendererBackend& backend) { GpuEnvironment::ExpectTheYawToTurnTheSkyAndNotTheDiffuseLightOfAnEvenSky(backend); });
    }

    TEST(SdlGpuEnvironmentPixelTest, AnOcclusionMapDimsTheEnvironmentAndKeepsTheEmission) {
        ForEachEnvironmentBackend([](SdlGpuRendererBackend& backend) { GpuEnvironment::ExpectAnOcclusionMapToDimTheEnvironmentAndKeepTheEmission(backend); });
    }

    TEST(SdlGpuEnvironmentPixelTest, TheSunsShadowLeavesTheEnvironmentBesideTheShadowMapAndTheMaps) {
        ForEachEnvironmentBackend([](SdlGpuRendererBackend& backend) { GpuEnvironment::ExpectTheSunsShadowToLeaveTheEnvironmentBesideTheShadowMapAndTheMaps(backend); });
    }

    TEST(SdlGpuEnvironmentPixelTest, PlainSurfaceAndSkinnedInstancesAreLitByTheEnvironment) {
        ForEachEnvironmentBackend([](SdlGpuRendererBackend& backend) { GpuEnvironment::ExpectPlainSurfaceAndSkinnedInstancesToBeLitByTheEnvironment(backend); });
    }

    TEST(SdlGpuEnvironmentPixelTest, FogFollowsTheOpticalDepthAndTheStartDistance) {
        ForEachEnvironmentBackend([](SdlGpuRendererBackend& backend) { GpuEnvironment::ExpectFogToFollowTheOpticalDepthAndTheStartDistance(backend); });
    }

    TEST(SdlGpuEnvironmentPixelTest, HeightFogFollowsTheCameraAndTheBaseHeight) {
        ForEachEnvironmentBackend([](SdlGpuRendererBackend& backend) { GpuEnvironment::ExpectHeightFogToFollowTheCameraAndTheBaseHeight(backend); });
    }

    TEST(SdlGpuEnvironmentPixelTest, FogLeavesTheAlphaOfATranslucentInstance) {
        ForEachEnvironmentBackend([](SdlGpuRendererBackend& backend) { GpuEnvironment::ExpectFogToLeaveTheAlphaOfATranslucentInstance(backend); });
    }

    TEST(SdlGpuEnvironmentPixelTest, TheSkyShowsTheEnvironmentAlongTheViewDirectionOfEachPixel) {
        ForEachEnvironmentBackend([](SdlGpuRendererBackend& backend) { GpuEnvironment::ExpectTheSkyToShowTheEnvironmentAlongTheViewDirectionOfEachPixel(backend); });
    }

    TEST(SdlGpuEnvironmentPixelTest, TheYawTurnsTheSkyOfTheBackground) {
        ForEachEnvironmentBackend([](SdlGpuRendererBackend& backend) { GpuEnvironment::ExpectTheYawToTurnTheSkyOfTheBackground(backend); });
    }

    TEST(SdlGpuEnvironmentPixelTest, InstancesCoverOrBlendOverTheSky) {
        ForEachEnvironmentBackend([](SdlGpuRendererBackend& backend) { GpuEnvironment::ExpectInstancesToCoverOrBlendOverTheSky(backend); });
    }

    TEST(SdlGpuEnvironmentPixelTest, TheSkyStaysUnfoggedWhereTheInstancesFade) {
        ForEachEnvironmentBackend([](SdlGpuRendererBackend& backend) { GpuEnvironment::ExpectTheSkyToStayUnfoggedWhereTheInstancesFade(backend); });
    }

    TEST(SdlGpuEnvironmentPixelTest, AnEnvironmentOfNoLightShowsItsSkyAndLeavesTheFlatAmbient) {
        ForEachEnvironmentBackend([](SdlGpuRendererBackend& backend) { GpuEnvironment::ExpectAnEnvironmentOfNoLightToShowItsSkyAndLeaveTheFlatAmbient(backend); });
    }

    TEST(SdlGpuEnvironmentPixelTest, TheSkyGoesThroughTheTonemap) {
        ForEachEnvironmentBackend([](SdlGpuRendererBackend& backend) { GpuEnvironment::ExpectTheSkyToGoThroughTheTonemap(backend); });
    }

    TEST(SdlGpuEnvironmentPixelTest, TheFirstAndTheLastColumnOfTheSkyBlendAtTheSeam) {
        ForEachEnvironmentBackend([](SdlGpuRendererBackend& backend) { GpuEnvironment::ExpectTheFirstAndTheLastColumnOfTheSkyToBlendAtTheSeam(backend); });
    }

    TEST(SdlGpuEnvironmentPixelTest, ABlendIsTheFirstSkyAtZeroTheSecondAtOneAndTheirMixBetween) {
        ForEachEnvironmentBackend([](SdlGpuRendererBackend& backend) { GpuEnvironment::ExpectABlendToBeTheFirstSkyAtZeroTheSecondAtOneAndTheirMixBetween(backend); });
    }

    TEST(SdlGpuEnvironmentPixelTest, NoSkyOfABlendBleedsIntoTheOtherAtThePoles) {
        ForEachEnvironmentBackend([](SdlGpuRendererBackend& backend) { GpuEnvironment::ExpectNoSkyOfABlendToBleedIntoTheOtherAtThePoles(backend); });
    }

    TEST(SdlGpuEnvironmentPixelTest, TheYawTurnsBothSkiesOfABlend) {
        ForEachEnvironmentBackend([](SdlGpuRendererBackend& backend) { GpuEnvironment::ExpectTheYawToTurnBothSkiesOfABlend(backend); });
    }

}  // namespace BECore::Tests
