#include <Common/GpuEnvironmentCases.h>
#include <WebGl/WebGlTestSupport.h>

// The environment light, the sky and the fog of Renderer3D on the WebGL backend: the pictures of the other GPU backends

namespace BECore::Tests {

    namespace {

        void WithEnvironmentBackend(FunctionRef<void(WebGlRendererBackend&)> body) {
            WithWebGlBackend(GpuEnvironment::kSceneWidth, GpuEnvironment::kSceneHeight, body);
        }

    }  // namespace

    TEST(WebGlEnvironmentPixelTest, ASurfaceTakesTheIrradianceOfItsNormalTimesTheIntensity) {
        WithEnvironmentBackend([](WebGlRendererBackend& backend) { GpuEnvironment::ExpectASurfaceToTakeTheIrradianceOfItsNormalTimesTheIntensity(backend); });
    }

    TEST(WebGlEnvironmentPixelTest, ASmoothMetalReflectsTheSkyAndARoughOneTheBlurredLevel) {
        WithEnvironmentBackend([](WebGlRendererBackend& backend) { GpuEnvironment::ExpectASmoothMetalToReflectTheSkyAndARoughOneTheBlurredLevel(backend); });
    }

    TEST(WebGlEnvironmentPixelTest, TheYawTurnsTheSkyAndNotTheDiffuseLightOfAnEvenSky) {
        WithEnvironmentBackend([](WebGlRendererBackend& backend) { GpuEnvironment::ExpectTheYawToTurnTheSkyAndNotTheDiffuseLightOfAnEvenSky(backend); });
    }

    TEST(WebGlEnvironmentPixelTest, AnOcclusionMapDimsTheEnvironmentAndKeepsTheEmission) {
        WithEnvironmentBackend([](WebGlRendererBackend& backend) { GpuEnvironment::ExpectAnOcclusionMapToDimTheEnvironmentAndKeepTheEmission(backend); });
    }

    TEST(WebGlEnvironmentPixelTest, TheSunsShadowLeavesTheEnvironmentBesideTheShadowMapAndTheMaps) {
        WithEnvironmentBackend([](WebGlRendererBackend& backend) { GpuEnvironment::ExpectTheSunsShadowToLeaveTheEnvironmentBesideTheShadowMapAndTheMaps(backend); });
    }

    TEST(WebGlEnvironmentPixelTest, PlainSurfaceAndSkinnedInstancesAreLitByTheEnvironment) {
        WithEnvironmentBackend([](WebGlRendererBackend& backend) { GpuEnvironment::ExpectPlainSurfaceAndSkinnedInstancesToBeLitByTheEnvironment(backend); });
    }

    TEST(WebGlEnvironmentPixelTest, FogFollowsTheOpticalDepthAndTheStartDistance) {
        WithEnvironmentBackend([](WebGlRendererBackend& backend) { GpuEnvironment::ExpectFogToFollowTheOpticalDepthAndTheStartDistance(backend); });
    }

    TEST(WebGlEnvironmentPixelTest, HeightFogFollowsTheCameraAndTheBaseHeight) {
        WithEnvironmentBackend([](WebGlRendererBackend& backend) { GpuEnvironment::ExpectHeightFogToFollowTheCameraAndTheBaseHeight(backend); });
    }

    TEST(WebGlEnvironmentPixelTest, FogLeavesTheAlphaOfATranslucentInstance) {
        WithEnvironmentBackend([](WebGlRendererBackend& backend) { GpuEnvironment::ExpectFogToLeaveTheAlphaOfATranslucentInstance(backend); });
    }

    TEST(WebGlEnvironmentPixelTest, TheSkyShowsTheEnvironmentAlongTheViewDirectionOfEachPixel) {
        WithEnvironmentBackend([](WebGlRendererBackend& backend) { GpuEnvironment::ExpectTheSkyToShowTheEnvironmentAlongTheViewDirectionOfEachPixel(backend); });
    }

    TEST(WebGlEnvironmentPixelTest, TheYawTurnsTheSkyOfTheBackground) {
        WithEnvironmentBackend([](WebGlRendererBackend& backend) { GpuEnvironment::ExpectTheYawToTurnTheSkyOfTheBackground(backend); });
    }

    TEST(WebGlEnvironmentPixelTest, InstancesCoverOrBlendOverTheSky) {
        WithEnvironmentBackend([](WebGlRendererBackend& backend) { GpuEnvironment::ExpectInstancesToCoverOrBlendOverTheSky(backend); });
    }

    TEST(WebGlEnvironmentPixelTest, TheSkyStaysUnfoggedWhereTheInstancesFade) {
        WithEnvironmentBackend([](WebGlRendererBackend& backend) { GpuEnvironment::ExpectTheSkyToStayUnfoggedWhereTheInstancesFade(backend); });
    }

    TEST(WebGlEnvironmentPixelTest, AnEnvironmentOfNoLightShowsItsSkyAndLeavesTheFlatAmbient) {
        WithEnvironmentBackend([](WebGlRendererBackend& backend) { GpuEnvironment::ExpectAnEnvironmentOfNoLightToShowItsSkyAndLeaveTheFlatAmbient(backend); });
    }

    TEST(WebGlEnvironmentPixelTest, TheSkyGoesThroughTheTonemap) {
        WithEnvironmentBackend([](WebGlRendererBackend& backend) { GpuEnvironment::ExpectTheSkyToGoThroughTheTonemap(backend); });
    }

    TEST(WebGlEnvironmentPixelTest, TheFirstAndTheLastColumnOfTheSkyBlendAtTheSeam) {
        WithEnvironmentBackend([](WebGlRendererBackend& backend) { GpuEnvironment::ExpectTheFirstAndTheLastColumnOfTheSkyToBlendAtTheSeam(backend); });
    }

    TEST(WebGlEnvironmentPixelTest, ABlendIsTheFirstSkyAtZeroTheSecondAtOneAndTheirMixBetween) {
        WithEnvironmentBackend([](WebGlRendererBackend& backend) { GpuEnvironment::ExpectABlendToBeTheFirstSkyAtZeroTheSecondAtOneAndTheirMixBetween(backend); });
    }

    TEST(WebGlEnvironmentPixelTest, NoSkyOfABlendBleedsIntoTheOtherAtThePoles) {
        WithEnvironmentBackend([](WebGlRendererBackend& backend) { GpuEnvironment::ExpectNoSkyOfABlendToBleedIntoTheOtherAtThePoles(backend); });
    }

    TEST(WebGlEnvironmentPixelTest, TheYawTurnsBothSkiesOfABlend) {
        WithEnvironmentBackend([](WebGlRendererBackend& backend) { GpuEnvironment::ExpectTheYawToTurnBothSkiesOfABlend(backend); });
    }

}  // namespace BECore::Tests
