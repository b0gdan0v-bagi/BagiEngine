#include <Common/GpuLightCases.h>
#include <WebGl/WebGlTestSupport.h>

// Renderer3D's local lights on the WebGL backend: the pictures of the other GPU backends

namespace BECore::Tests {

    namespace {

        void WithLightBackend(FunctionRef<void(WebGlRendererBackend& backend)> body) {
            WithWebGlBackend(GpuLight::kWidth, GpuLight::kHeight, body);
        }

    }  // namespace

    TEST(WebGlLightPixelTest, APointLightFadesWithTheDistanceAndEndsAtItsRange) {
        WithLightBackend([](WebGlRendererBackend& backend) { GpuLight::ExpectAPointLightToFadeWithTheDistanceAndEndAtItsRange(backend); });
    }

    TEST(WebGlLightPixelTest, ASpotLightsItsConeAlone) {
        WithLightBackend([](WebGlRendererBackend& backend) { GpuLight::ExpectASpotToLightItsConeAlone(backend); });
    }

    TEST(WebGlLightPixelTest, EachInstanceOfADrawTakesItsOwnLamps) {
        WithLightBackend([](WebGlRendererBackend& backend) { GpuLight::ExpectEachInstanceOfADrawToTakeItsOwnLamps(backend); });
    }

    TEST(WebGlLightPixelTest, SurfaceAndSkinnedMeshesTakeALocalLight) {
        WithLightBackend([](WebGlRendererBackend& backend) { GpuLight::ExpectSurfaceAndSkinnedMeshesToTakeALocalLight(backend); });
    }

    TEST(WebGlLightPixelTest, ALocalLightAddsInsideTheSunsShadow) {
        WithLightBackend([](WebGlRendererBackend& backend) { GpuLight::ExpectALocalLightToAddInsideTheSunsShadow(backend); });
    }

}  // namespace BECore::Tests
