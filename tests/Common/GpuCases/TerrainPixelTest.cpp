#include <Common/GpuCases/GpuTestBackend.h>
#include <Common/GpuTerrainCases.h>

namespace BECore::Tests {

    TEST(BE_GPU_SUITE(TerrainPixelTest), AWeightMapMixesFourLayersLitAsTheEnginesSurfaces) {
        GpuBackend::ForEach(GpuTerrain::kSide, GpuTerrain::kSide, [](IRenderer& backend) { GpuTerrain::ExpectAWeightMapToMixFourLayersLitAsSurfaces(backend); });
    }

    TEST(BE_GPU_SUITE(TerrainPixelTest), ASkirtTakesTheShadowOfTheEdgeAboveIt) {
        GpuBackend::ForEach(GpuTerrain::kSide, GpuTerrain::kSide, [](IRenderer& backend) { GpuTerrain::ExpectASkirtToTakeTheShadowOfTheEdgeAboveIt(backend); });
    }

}  // namespace BECore::Tests
