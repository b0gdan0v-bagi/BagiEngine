#include <Common/GpuTerrainCases.h>
#include <SdlGpu/SdlGpuTestSupport.h>

namespace BECore::Tests {

    TEST(SdlGpuTerrainPixelTest, AWeightMapMixesFourLayersLitAsTheEnginesSurfaces) {
        ForEachSdlGpuBackend(GpuTerrain::kSide, GpuTerrain::kSide, [](SdlGpuRendererBackend& backend, SdlGpuDriver) { GpuTerrain::ExpectAWeightMapToMixFourLayersLitAsSurfaces(backend); });
    }

}  // namespace BECore::Tests
