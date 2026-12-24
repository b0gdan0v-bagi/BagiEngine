#include <Common/GpuVegetationCases.h>
#include <SdlGpu/SdlGpuTestSupport.h>

namespace BECore::Tests {

    TEST(SdlGpuVegetationPixelTest, ACutoutShadowsTheFloorWhereItIsOpaqueAlone) {
        ForEachSdlGpuBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](SdlGpuRendererBackend& backend, SdlGpuDriver) { GpuVegetation::ExpectACutoutToCastACutOutShadow(backend); });
    }

    TEST(SdlGpuVegetationPixelTest, ALeafPassesTheSunThroughFromBehind) {
        ForEachSdlGpuBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](SdlGpuRendererBackend& backend, SdlGpuDriver) { GpuVegetation::ExpectALeafToPassTheSunThrough(backend); });
    }

}  // namespace BECore::Tests
