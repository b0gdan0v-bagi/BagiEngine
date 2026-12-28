#include <Common/GpuCases/GpuTestBackend.h>
#include <Common/GpuTerrainCases.h>

namespace BECore::Tests {

    TEST(BE_GPU_SUITE(TerrainPixelTest), AWeightMapMixesFourLayersLitAsTheEnginesSurfaces) {
        GpuBackend::ForEach(GpuTerrain::kSide, GpuTerrain::kSide, [](IRenderer& backend) { GpuTerrain::ExpectAWeightMapToMixFourLayersLitAsSurfaces(backend); });
    }

}  // namespace BECore::Tests
