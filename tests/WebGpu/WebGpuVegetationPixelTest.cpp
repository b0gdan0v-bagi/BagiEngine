#include <Common/GpuVegetationCases.h>
#include <WebGpu/WebGpuTestSupport.h>

// What plants ask of the renderer on the WebGPU backend: the pictures of the other GPU backends

namespace BECore::Tests {

    TEST(WebGpuVegetationPixelTest, ACutoutShadowsTheFloorWhereItIsOpaqueAlone) {
        WithWebGpuBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](WebGpuRendererBackend& backend) { GpuVegetation::ExpectACutoutToCastACutOutShadow(backend); });
    }

}  // namespace BECore::Tests
