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

}  // namespace BECore::Tests
