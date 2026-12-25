#include <Common/GpuTerrainCases.h>
#include <WebGl/WebGlTestSupport.h>

namespace BECore::Tests {

    TEST(WebGlTerrainPixelTest, AWeightMapMixesFourLayersLitAsTheEnginesSurfaces) {
        WithWebGlBackend(GpuTerrain::kSide, GpuTerrain::kSide, [](WebGlRendererBackend& backend) { GpuTerrain::ExpectAWeightMapToMixFourLayersLitAsSurfaces(backend); });
    }

}  // namespace BECore::Tests
