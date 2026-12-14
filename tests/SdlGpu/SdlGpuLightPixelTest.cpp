#include <Common/GpuLightCases.h>
#include <SdlGpu/SdlGpuTestSupport.h>

namespace BECore::Tests {

    namespace {

        void ForEachLightBackend(FunctionRef<void(SdlGpuRendererBackend&)> body) {
            ForEachSdlGpuBackend(GpuLight::kWidth, GpuLight::kHeight, [&body](SdlGpuRendererBackend& backend, SdlGpuDriver) { body(backend); });
        }

    }  // namespace

    TEST(SdlGpuLightPixelTest, APointLightFadesWithTheDistanceAndEndsAtItsRange) {
        ForEachLightBackend([](SdlGpuRendererBackend& backend) { GpuLight::ExpectAPointLightToFadeWithTheDistanceAndEndAtItsRange(backend); });
    }

    TEST(SdlGpuLightPixelTest, ASpotLightsItsConeAlone) {
        ForEachLightBackend([](SdlGpuRendererBackend& backend) { GpuLight::ExpectASpotToLightItsConeAlone(backend); });
    }

    TEST(SdlGpuLightPixelTest, EachInstanceOfADrawTakesItsOwnLamps) {
        ForEachLightBackend([](SdlGpuRendererBackend& backend) { GpuLight::ExpectEachInstanceOfADrawToTakeItsOwnLamps(backend); });
    }

    TEST(SdlGpuLightPixelTest, SurfaceAndSkinnedMeshesTakeALocalLight) {
        ForEachLightBackend([](SdlGpuRendererBackend& backend) { GpuLight::ExpectSurfaceAndSkinnedMeshesToTakeALocalLight(backend); });
    }

    TEST(SdlGpuLightPixelTest, ALocalLightAddsInsideTheSunsShadow) {
        ForEachLightBackend([](SdlGpuRendererBackend& backend) { GpuLight::ExpectALocalLightToAddInsideTheSunsShadow(backend); });
    }

}  // namespace BECore::Tests
