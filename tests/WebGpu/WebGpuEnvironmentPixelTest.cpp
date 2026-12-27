#include <Common/GpuEnvironmentCases.h>
#include <WebGpu/WebGpuTestSupport.h>

// The environment light, the sky and the fog of Renderer3D on the WebGPU backend: the pictures of the other GPU backends

namespace BECore::Tests {

    namespace {

        void WithEnvironmentBackend(FunctionRef<void(WebGpuRendererBackend&)> body) {
            WithWebGpuBackend(GpuEnvironment::kSceneWidth, GpuEnvironment::kSceneHeight, body);
        }

    }  // namespace

    TEST(WebGpuEnvironmentPixelTest, ASurfaceTakesTheIrradianceOfItsNormalTimesTheIntensity) {
        WithEnvironmentBackend([](WebGpuRendererBackend& backend) { GpuEnvironment::ExpectASurfaceToTakeTheIrradianceOfItsNormalTimesTheIntensity(backend); });
    }

    TEST(WebGpuEnvironmentPixelTest, ASmoothMetalReflectsTheSkyAndARoughOneTheBlurredLevel) {
        WithEnvironmentBackend([](WebGpuRendererBackend& backend) { GpuEnvironment::ExpectASmoothMetalToReflectTheSkyAndARoughOneTheBlurredLevel(backend); });
    }

    TEST(WebGpuEnvironmentPixelTest, TheYawTurnsTheSkyAndNotTheDiffuseLightOfAnEvenSky) {
        WithEnvironmentBackend([](WebGpuRendererBackend& backend) { GpuEnvironment::ExpectTheYawToTurnTheSkyAndNotTheDiffuseLightOfAnEvenSky(backend); });
    }

    TEST(WebGpuEnvironmentPixelTest, AnOcclusionMapDimsTheEnvironmentAndKeepsTheEmission) {
        WithEnvironmentBackend([](WebGpuRendererBackend& backend) { GpuEnvironment::ExpectAnOcclusionMapToDimTheEnvironmentAndKeepTheEmission(backend); });
    }

    TEST(WebGpuEnvironmentPixelTest, TheSunsShadowLeavesTheEnvironmentBesideTheShadowMapAndTheMaps) {
        WithEnvironmentBackend([](WebGpuRendererBackend& backend) { GpuEnvironment::ExpectTheSunsShadowToLeaveTheEnvironmentBesideTheShadowMapAndTheMaps(backend); });
    }

    TEST(WebGpuEnvironmentPixelTest, PlainSurfaceAndSkinnedInstancesAreLitByTheEnvironment) {
        WithEnvironmentBackend([](WebGpuRendererBackend& backend) { GpuEnvironment::ExpectPlainSurfaceAndSkinnedInstancesToBeLitByTheEnvironment(backend); });
    }

    TEST(WebGpuEnvironmentPixelTest, FogFollowsTheOpticalDepthAndTheStartDistance) {
        WithEnvironmentBackend([](WebGpuRendererBackend& backend) { GpuEnvironment::ExpectFogToFollowTheOpticalDepthAndTheStartDistance(backend); });
    }

    TEST(WebGpuEnvironmentPixelTest, HeightFogFollowsTheCameraAndTheBaseHeight) {
        WithEnvironmentBackend([](WebGpuRendererBackend& backend) { GpuEnvironment::ExpectHeightFogToFollowTheCameraAndTheBaseHeight(backend); });
    }

    TEST(WebGpuEnvironmentPixelTest, FogLeavesTheAlphaOfATranslucentInstance) {
        WithEnvironmentBackend([](WebGpuRendererBackend& backend) { GpuEnvironment::ExpectFogToLeaveTheAlphaOfATranslucentInstance(backend); });
    }

    TEST(WebGpuEnvironmentPixelTest, TheSkyShowsTheEnvironmentAlongTheViewDirectionOfEachPixel) {
        WithEnvironmentBackend([](WebGpuRendererBackend& backend) { GpuEnvironment::ExpectTheSkyToShowTheEnvironmentAlongTheViewDirectionOfEachPixel(backend); });
    }

    TEST(WebGpuEnvironmentPixelTest, TheYawTurnsTheSkyOfTheBackground) {
        WithEnvironmentBackend([](WebGpuRendererBackend& backend) { GpuEnvironment::ExpectTheYawToTurnTheSkyOfTheBackground(backend); });
    }

    TEST(WebGpuEnvironmentPixelTest, InstancesCoverOrBlendOverTheSky) {
        WithEnvironmentBackend([](WebGpuRendererBackend& backend) { GpuEnvironment::ExpectInstancesToCoverOrBlendOverTheSky(backend); });
    }

    TEST(WebGpuEnvironmentPixelTest, TheSkyStaysUnfoggedWhereTheInstancesFade) {
        WithEnvironmentBackend([](WebGpuRendererBackend& backend) { GpuEnvironment::ExpectTheSkyToStayUnfoggedWhereTheInstancesFade(backend); });
    }

    TEST(WebGpuEnvironmentPixelTest, AnEnvironmentOfNoLightShowsItsSkyAndLeavesTheFlatAmbient) {
        WithEnvironmentBackend([](WebGpuRendererBackend& backend) { GpuEnvironment::ExpectAnEnvironmentOfNoLightToShowItsSkyAndLeaveTheFlatAmbient(backend); });
    }

    TEST(WebGpuEnvironmentPixelTest, TheSkyGoesThroughTheTonemap) {
        WithEnvironmentBackend([](WebGpuRendererBackend& backend) { GpuEnvironment::ExpectTheSkyToGoThroughTheTonemap(backend); });
    }

    TEST(WebGpuEnvironmentPixelTest, TheFirstAndTheLastColumnOfTheSkyBlendAtTheSeam) {
        WithEnvironmentBackend([](WebGpuRendererBackend& backend) { GpuEnvironment::ExpectTheFirstAndTheLastColumnOfTheSkyToBlendAtTheSeam(backend); });
    }

    TEST(WebGpuEnvironmentPixelTest, ABlendIsTheFirstSkyAtZeroTheSecondAtOneAndTheirMixBetween) {
        WithEnvironmentBackend([](WebGpuRendererBackend& backend) { GpuEnvironment::ExpectABlendToBeTheFirstSkyAtZeroTheSecondAtOneAndTheirMixBetween(backend); });
    }

    TEST(WebGpuEnvironmentPixelTest, NoSkyOfABlendBleedsIntoTheOtherAtThePoles) {
        WithEnvironmentBackend([](WebGpuRendererBackend& backend) { GpuEnvironment::ExpectNoSkyOfABlendToBleedIntoTheOtherAtThePoles(backend); });
    }

    TEST(WebGpuEnvironmentPixelTest, TheYawTurnsBothSkiesOfABlend) {
        WithEnvironmentBackend([](WebGpuRendererBackend& backend) { GpuEnvironment::ExpectTheYawToTurnBothSkiesOfABlend(backend); });
    }

}  // namespace BECore::Tests
