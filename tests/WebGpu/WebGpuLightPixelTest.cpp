#include <Common/GpuLightCases.h>
#include <WebGpu/WebGpuTestSupport.h>

// Renderer3D's local lights on the WebGPU backend: the pictures of the other GPU backends

namespace BECore::Tests {

    namespace {

        void WithLightBackend(FunctionRef<void(WebGpuRendererBackend& backend)> body) {
            WithWebGpuBackend(GpuLight::kWidth, GpuLight::kHeight, body);
        }

    }  // namespace

    TEST(WebGpuLightPixelTest, APointLightFadesWithTheDistanceAndEndsAtItsRange) {
        WithLightBackend([](WebGpuRendererBackend& backend) { GpuLight::ExpectAPointLightToFadeWithTheDistanceAndEndAtItsRange(backend); });
    }

    TEST(WebGpuLightPixelTest, ASpotLightsItsConeAlone) {
        WithLightBackend([](WebGpuRendererBackend& backend) { GpuLight::ExpectASpotToLightItsConeAlone(backend); });
    }

    TEST(WebGpuLightPixelTest, EachInstanceOfADrawTakesItsOwnLamps) {
        WithLightBackend([](WebGpuRendererBackend& backend) { GpuLight::ExpectEachInstanceOfADrawToTakeItsOwnLamps(backend); });
    }

    TEST(WebGpuLightPixelTest, SurfaceAndSkinnedMeshesTakeALocalLight) {
        WithLightBackend([](WebGpuRendererBackend& backend) { GpuLight::ExpectSurfaceAndSkinnedMeshesToTakeALocalLight(backend); });
    }

    TEST(WebGpuLightPixelTest, ALocalLightAddsInsideTheSunsShadow) {
        WithLightBackend([](WebGpuRendererBackend& backend) { GpuLight::ExpectALocalLightToAddInsideTheSunsShadow(backend); });
    }

}  // namespace BECore::Tests
