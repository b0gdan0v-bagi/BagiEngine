#include <Common/GpuVegetationCases.h>
#include <WebGl/WebGlTestSupport.h>

// What plants ask of the renderer on the WebGL backend: the pictures of the other GPU backends

namespace BECore::Tests {

    TEST(WebGlVegetationPixelTest, ACutoutShadowsTheFloorWhereItIsOpaqueAlone) {
        WithWebGlBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](WebGlRendererBackend& backend) { GpuVegetation::ExpectACutoutToCastACutOutShadow(backend); });
    }

}  // namespace BECore::Tests
