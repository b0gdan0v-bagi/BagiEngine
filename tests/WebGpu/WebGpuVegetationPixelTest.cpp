#include <Common/GpuVegetationCases.h>
#include <WebGpu/WebGpuTestSupport.h>

// What plants ask of the renderer on the WebGPU backend: the pictures of the other GPU backends

namespace BECore::Tests {

    TEST(WebGpuVegetationPixelTest, ACutoutShadowsTheFloorWhereItIsOpaqueAlone) {
        WithWebGpuBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](WebGpuRendererBackend& backend) { GpuVegetation::ExpectACutoutToCastACutOutShadow(backend); });
    }

    TEST(WebGpuVegetationPixelTest, ALeafPassesTheSunThroughFromBehind) {
        WithWebGpuBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](WebGpuRendererBackend& backend) { GpuVegetation::ExpectALeafToPassTheSunThrough(backend); });
    }

    TEST(WebGpuVegetationPixelTest, TheWindBendsAPostAndItsShadowFromItsRoot) {
        WithWebGpuBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](WebGpuRendererBackend& backend) { GpuVegetation::ExpectTheWindToBendAPostAndItsShadow(backend); });
    }

    TEST(WebGpuVegetationPixelTest, TwoCopiesSwayEachByItsOwnPhase) {
        WithWebGpuBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](WebGpuRendererBackend& backend) { GpuVegetation::ExpectTwoPhasesToLeanUnalike(backend); });
    }

}  // namespace BECore::Tests
