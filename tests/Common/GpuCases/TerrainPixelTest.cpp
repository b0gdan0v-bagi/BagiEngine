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
        GpuBackend::ForEach(GpuTerrain::kSide, GpuTerrain::kSide, [](IRenderer& backend) { GpuTerrain::ExpectADetiledLayerNotToRepeat(backend, true); });
    }

    TEST(BE_GPU_SUITE(TerrainPixelTest), ACheaplyDetiledLayerDoesNotRepeat) {
        GpuBackend::ForEach(GpuTerrain::kSide, GpuTerrain::kSide, [](IRenderer& backend) { GpuTerrain::ExpectADetiledLayerNotToRepeat(backend, false); });
    }

    TEST(BE_GPU_SUITE(TerrainPixelTest), ADetiledLayerOfOneColourIsDrawnAsWithout) {
        GpuBackend::ForEach(GpuTerrain::kSide, GpuTerrain::kSide, [](IRenderer& backend) { GpuTerrain::ExpectADetiledLayerOfOneColourToBeDrawnAsWithout(backend); });
    }

    TEST(BE_GPU_SUITE(TerrainPixelTest), ADetiledLayerHasNoSeamBetweenItsCells) {
        GpuBackend::ForEach(GpuTerrain::kSide, GpuTerrain::kSide, [](IRenderer& backend) { GpuTerrain::ExpectADetiledLayerToHaveNoSeamBetweenItsCells(backend, true); });
    }

    TEST(BE_GPU_SUITE(TerrainPixelTest), ACheaplyDetiledLayerHasNoSeamBetweenItsCells) {
        GpuBackend::ForEach(GpuTerrain::kSide, GpuTerrain::kSide, [](IRenderer& backend) { GpuTerrain::ExpectADetiledLayerToHaveNoSeamBetweenItsCells(backend, false); });
    }

    TEST(BE_GPU_SUITE(TerrainPixelTest), ADetiledGroundHasNoSeamBetweenTiles) {
        GpuBackend::ForEach(GpuTerrain::kSide, GpuTerrain::kSide, [](IRenderer& backend) { GpuTerrain::ExpectADetiledGroundToHaveNoSeamBetweenTiles(backend, true); });
    }

    TEST(BE_GPU_SUITE(TerrainPixelTest), ACheaplyDetiledGroundHasNoSeamBetweenTiles) {
        GpuBackend::ForEach(GpuTerrain::kSide, GpuTerrain::kSide, [](IRenderer& backend) { GpuTerrain::ExpectADetiledGroundToHaveNoSeamBetweenTiles(backend, false); });
    }

    TEST(BE_GPU_SUITE(TerrainPixelTest), ADetiledLayerReadsItsMips) {
        GpuBackend::ForEach(GpuTerrain::kSide, GpuTerrain::kSide, [](IRenderer& backend) { GpuTerrain::ExpectADetiledLayerToReadItsMips(backend); });
    }

    TEST(BE_GPU_SUITE(TerrainPixelTest), VariationChangesTheBrightnessWithinItsBound) {
        GpuBackend::ForEach(GpuTerrain::kSide, GpuTerrain::kSide, [](IRenderer& backend) { GpuTerrain::ExpectVariationToChangeTheBrightnessWithinItsBound(backend); });
    }

    TEST(BE_GPU_SUITE(TerrainPixelTest), TheCheaperDetilingIsAnotherPicture) {
        GpuBackend::ForEach(GpuTerrain::kSide, GpuTerrain::kSide, [](IRenderer& backend) { GpuTerrain::ExpectTheCheaperDetilingToBeAnotherPicture(backend); });
    }

}  // namespace BECore::Tests
