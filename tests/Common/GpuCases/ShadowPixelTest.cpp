#include <Common/GpuCases/GpuTestBackend.h>
#include <Common/GpuShadowCases.h>

namespace BECore::Tests {

    TEST(BE_GPU_SUITE(ShadowPixelTest), WhatADepthOnlyPassPutIntoTheMapIsDarkAndTheRestLit) {
        GpuBackend::ForEach(GpuShadow::kSize, GpuShadow::kSize, [](IRenderer& backend) { GpuShadow::ExpectTheMapOfADepthOnlyPassToDarkenWhatItCovers(backend); });
    }

    TEST(BE_GPU_SUITE(ShadowPixelTest), AShadowEdgeMovedByAPartOfATexelGivesTheShareInBetween) {
        GpuBackend::ForEach(GpuShadow::kSize, GpuShadow::kSize, [](IRenderer& backend) { GpuShadow::ExpectAShadowEdgeToSoftenByThePartOfATexelItCrosses(backend); });
    }

    TEST(BE_GPU_SUITE(ShadowPixelTest), TheBiasGrowsWhereTheLightMeetsTheSurfaceAtASlant) {
        GpuBackend::ForEach(GpuShadow::kSize, GpuShadow::kSize, [](IRenderer& backend) { GpuShadow::ExpectTheBiasToGrowWithTheSlant(backend); });
    }

    TEST(BE_GPU_SUITE(ShadowPixelTest), ADepthTextureOfAColorPassIsSampledAndLoadedAgain) {
        GpuBackend::ForEach(GpuShadow::kSize, GpuShadow::kSize, [](IRenderer& backend) { GpuShadow::ExpectADepthTextureOfAColorPassToBeSampledAndLoadedAgain(backend, GpuBackend::FramesInFlight()); });
    }

    TEST(BE_GPU_SUITE(ShadowPixelTest), AMapIsSampledOverManyFramesAndReplacedWhileTheyAreInFlight) {
        GpuBackend::ForEach(GpuShadow::kSize, GpuShadow::kSize, [](IRenderer& backend) { GpuShadow::ExpectAMapToBeSampledOverManyFramesAndReplaced(backend, GpuBackend::FramesInFlight()); });
    }

    TEST(BE_GPU_SUITE(ShadowPixelTest), AMapNothingWroteOrTheAttachmentOfThePassIsNotSampled) {
        GpuBackend::ForEach(GpuShadow::kSize, GpuShadow::kSize, [](IRenderer& backend) { GpuShadow::ExpectAMapNothingWroteOrAnAttachmentNotToBeSampled(backend); });
    }

    TEST(BE_GPU_SUITE(ShadowPixelTest), RendererThreeDCastsTheShadowOfACubeOntoTheFloorAndLeavesTheRestAsItWas) {
        GpuBackend::ForEach(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](IRenderer& backend) { GpuShadow::ExpectRendererThreeDToCastTheShadowOfACube(backend); });
    }

    TEST(BE_GPU_SUITE(ShadowPixelTest), RendererThreeDCastsAShadowUnderALightStraightDown) {
        GpuBackend::ForEach(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](IRenderer& backend) { GpuShadow::ExpectRendererThreeDToCastAShadowStraightDown(backend); });
    }

    TEST(BE_GPU_SUITE(ShadowPixelTest), CascadesShadowTheFloorAsOneMapDoesFromWhicheverTile) {
        GpuBackend::ForEach(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](IRenderer& backend) { GpuShadow::ExpectCascadesToShadowTheFloorAsOneMapDoes(backend); });
    }

    TEST(BE_GPU_SUITE(ShadowPixelTest), AFarCascadeCastsAShadowUpToTheDistanceAndNoneIsSeenPastIt) {
        GpuBackend::ForEach(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](IRenderer& backend) { GpuShadow::ExpectAFarCascadeToShadowUpToTheDistanceAndNoFurther(backend); });
    }

    TEST(BE_GPU_SUITE(ShadowPixelTest), ACasterHighAboveTheViewStillCastsIntoItsCascade) {
        GpuBackend::ForEach(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](IRenderer& backend) { GpuShadow::ExpectACasterHighAboveTheViewToCastIntoItsCascade(backend); });
    }

}  // namespace BECore::Tests
