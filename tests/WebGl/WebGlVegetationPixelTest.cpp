#include <Common/GpuVegetationCases.h>
#include <WebGl/WebGlTestSupport.h>

// What plants ask of the renderer on the WebGL backend: the pictures of the other GPU backends

namespace BECore::Tests {

    TEST(WebGlVegetationPixelTest, ACutoutShadowsTheFloorWhereItIsOpaqueAlone) {
        WithWebGlBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](WebGlRendererBackend& backend) { GpuVegetation::ExpectACutoutToCastACutOutShadow(backend); });
    }

    TEST(WebGlVegetationPixelTest, ALeafPassesTheSunThroughFromBehind) {
        WithWebGlBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](WebGlRendererBackend& backend) { GpuVegetation::ExpectALeafToPassTheSunThrough(backend); });
    }

    TEST(WebGlVegetationPixelTest, TheWindBendsAPostAndItsShadowFromItsRoot) {
        WithWebGlBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](WebGlRendererBackend& backend) { GpuVegetation::ExpectTheWindToBendAPostAndItsShadow(backend); });
    }

    TEST(WebGlVegetationPixelTest, TwoCopiesSwayEachByItsOwnPhase) {
        WithWebGlBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](WebGlRendererBackend& backend) { GpuVegetation::ExpectTwoPhasesToLeanUnalike(backend); });
    }

}  // namespace BECore::Tests
