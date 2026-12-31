#include <Common/GpuCases/GpuTestBackend.h>
#include <Common/GpuTerrainCases.h>

namespace BECore::Tests {

    TEST(BE_GPU_SUITE(TerrainPixelTest), AWeightMapMixesFourLayersLitAsTheEnginesSurfaces) {
        GpuBackend::ForEach(GpuTerrain::kSide, GpuTerrain::kSide, [](IRenderer& backend) { GpuTerrain::ExpectAWeightMapToMixFourLayersLitAsSurfaces(backend); });
    }

    TEST(BE_GPU_SUITE(TerrainPixelTest), ASkirtTakesTheShadowOfTheEdgeAboveIt) {
        GpuBackend::ForEach(GpuTerrain::kSide, GpuTerrain::kSide, [](IRenderer& backend) { GpuTerrain::ExpectASkirtToTakeTheShadowOfTheEdgeAboveIt(backend); });
    }

    TEST(BE_GPU_SUITE(TerrainPixelTest), ADetiledLayerDoesNotRepeat) {
        GpuBackend::ForEach(GpuTerrain::kSide, GpuTerrain::kSide, [](IRenderer& backend) { GpuTerrain::ExpectADetiledLayerNotToRepeat(backend); });
    }

    TEST(BE_GPU_SUITE(TerrainPixelTest), ADetiledLayerOfOneColourIsDrawnAsWithout) {
        GpuBackend::ForEach(GpuTerrain::kSide, GpuTerrain::kSide, [](IRenderer& backend) { GpuTerrain::ExpectADetiledLayerOfOneColourToBeDrawnAsWithout(backend); });
    }

    TEST(BE_GPU_SUITE(TerrainPixelTest), ADetiledLayerHasNoSeamBetweenItsCells) {
        GpuBackend::ForEach(GpuTerrain::kSide, GpuTerrain::kSide, [](IRenderer& backend) { GpuTerrain::ExpectADetiledLayerToHaveNoSeamBetweenItsCells(backend); });
    }

    TEST(BE_GPU_SUITE(TerrainPixelTest), ADetiledGroundHasNoSeamBetweenTiles) {
        GpuBackend::ForEach(GpuTerrain::kSide, GpuTerrain::kSide, [](IRenderer& backend) { GpuTerrain::ExpectADetiledGroundToHaveNoSeamBetweenTiles(backend); });
    }

    TEST(BE_GPU_SUITE(TerrainPixelTest), ADetiledLayerReadsItsMips) {
        GpuBackend::ForEach(GpuTerrain::kSide, GpuTerrain::kSide, [](IRenderer& backend) { GpuTerrain::ExpectADetiledLayerToReadItsMips(backend); });
    }

    TEST(BE_GPU_SUITE(TerrainPixelTest), VariationChangesTheBrightnessWithinItsBound) {
        GpuBackend::ForEach(GpuTerrain::kSide, GpuTerrain::kSide, [](IRenderer& backend) { GpuTerrain::ExpectVariationToChangeTheBrightnessWithinItsBound(backend); });
    }

}  // namespace BECore::Tests
