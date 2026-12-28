#include <Common/GpuCases/GpuTestBackend.h>
#include <Common/GpuLightCases.h>

namespace BECore::Tests {

    namespace {

        void ForEachLightBackend(FunctionRef<void(IRenderer&)> body) {
            GpuBackend::ForEach(GpuLight::kWidth, GpuLight::kHeight, body);
        }

    }  // namespace

    TEST(BE_GPU_SUITE(LightPixelTest), APointLightFadesWithTheDistanceAndEndsAtItsRange) {
        ForEachLightBackend([](IRenderer& backend) { GpuLight::ExpectAPointLightToFadeWithTheDistanceAndEndAtItsRange(backend); });
    }

    TEST(BE_GPU_SUITE(LightPixelTest), ASpotLightsItsConeAlone) {
        ForEachLightBackend([](IRenderer& backend) { GpuLight::ExpectASpotToLightItsConeAlone(backend); });
    }

    TEST(BE_GPU_SUITE(LightPixelTest), EachInstanceOfADrawTakesItsOwnLamps) {
        ForEachLightBackend([](IRenderer& backend) { GpuLight::ExpectEachInstanceOfADrawToTakeItsOwnLamps(backend); });
    }

    TEST(BE_GPU_SUITE(LightPixelTest), SurfaceAndSkinnedMeshesTakeALocalLight) {
        ForEachLightBackend([](IRenderer& backend) { GpuLight::ExpectSurfaceAndSkinnedMeshesToTakeALocalLight(backend); });
    }

    TEST(BE_GPU_SUITE(LightPixelTest), ALocalLightAddsInsideTheSunsShadow) {
        ForEachLightBackend([](IRenderer& backend) { GpuLight::ExpectALocalLightToAddInsideTheSunsShadow(backend); });
    }

}  // namespace BECore::Tests
