#include <Common/GpuTerrainCases.h>
#include <WebGpu/WebGpuTestSupport.h>

namespace BECore::Tests {

    TEST(WebGpuTerrainPixelTest, AWeightMapMixesFourLayersLitAsTheEnginesSurfaces) {
        WithWebGpuBackend(GpuTerrain::kSide, GpuTerrain::kSide, [](WebGpuRendererBackend& backend) { GpuTerrain::ExpectAWeightMapToMixFourLayersLitAsSurfaces(backend); });
    }

}  // namespace BECore::Tests
