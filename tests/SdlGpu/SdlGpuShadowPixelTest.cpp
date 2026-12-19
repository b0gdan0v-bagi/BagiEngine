#include <Common/GpuShadowCases.h>
#include <SdlGpu/SdlGpuTestSupport.h>

namespace BECore::Tests {

    namespace {

        void ForEachShadowBackend(uint32_t width, uint32_t height, FunctionRef<void(SdlGpuRendererBackend&)> body) {
            ForEachSdlGpuBackend(width, height, [&body](SdlGpuRendererBackend& backend, SdlGpuDriver) { body(backend); });
        }

    }  // namespace

    TEST(SdlGpuShadowPixelTest, WhatADepthOnlyPassPutIntoTheMapIsDarkAndTheRestLit) {
        ForEachShadowBackend(GpuShadow::kSize, GpuShadow::kSize, [](SdlGpuRendererBackend& backend) { GpuShadow::ExpectTheMapOfADepthOnlyPassToDarkenWhatItCovers(backend); });
    }

    TEST(SdlGpuShadowPixelTest, AShadowEdgeMovedByAPartOfATexelGivesTheShareInBetween) {
        ForEachShadowBackend(GpuShadow::kSize, GpuShadow::kSize, [](SdlGpuRendererBackend& backend) { GpuShadow::ExpectAShadowEdgeToSoftenByThePartOfATexelItCrosses(backend); });
    }

    TEST(SdlGpuShadowPixelTest, TheBiasGrowsWhereTheLightMeetsTheSurfaceAtASlant) {
        ForEachShadowBackend(GpuShadow::kSize, GpuShadow::kSize, [](SdlGpuRendererBackend& backend) { GpuShadow::ExpectTheBiasToGrowWithTheSlant(backend); });
    }

    TEST(SdlGpuShadowPixelTest, ADepthTextureOfAColorPassIsSampledAndLoadedAgain) {
        ForEachShadowBackend(GpuShadow::kSize, GpuShadow::kSize,
                             [](SdlGpuRendererBackend& backend) { GpuShadow::ExpectADepthTextureOfAColorPassToBeSampledAndLoadedAgain(backend, SdlGpuRendererBackend::kMaxFramesInFlight); });
    }

    TEST(SdlGpuShadowPixelTest, AMapIsSampledOverManyFramesAndReplacedWhileTheyAreInFlight) {
        ForEachShadowBackend(GpuShadow::kSize, GpuShadow::kSize,
                             [](SdlGpuRendererBackend& backend) { GpuShadow::ExpectAMapToBeSampledOverManyFramesAndReplaced(backend, SdlGpuRendererBackend::kMaxFramesInFlight); });
    }

    TEST(SdlGpuShadowPixelTest, AMapNothingWroteOrTheAttachmentOfThePassIsNotSampled) {
        ForEachShadowBackend(GpuShadow::kSize, GpuShadow::kSize, [](SdlGpuRendererBackend& backend) { GpuShadow::ExpectAMapNothingWroteOrAnAttachmentNotToBeSampled(backend); });
    }

    TEST(SdlGpuShadowPixelTest, RendererThreeDCastsTheShadowOfACubeOntoTheFloorAndLeavesTheRestAsItWas) {
        ForEachShadowBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](SdlGpuRendererBackend& backend) { GpuShadow::ExpectRendererThreeDToCastTheShadowOfACube(backend); });
    }

    TEST(SdlGpuShadowPixelTest, RendererThreeDCastsAShadowUnderALightStraightDown) {
        ForEachShadowBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](SdlGpuRendererBackend& backend) { GpuShadow::ExpectRendererThreeDToCastAShadowStraightDown(backend); });
    }

    TEST(SdlGpuShadowPixelTest, CascadesShadowTheFloorAsOneMapDoesFromWhicheverTile) {
        ForEachShadowBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](SdlGpuRendererBackend& backend) { GpuShadow::ExpectCascadesToShadowTheFloorAsOneMapDoes(backend); });
    }

    TEST(SdlGpuShadowPixelTest, AFarCascadeCastsAShadowUpToTheDistanceAndNoneIsSeenPastIt) {
        ForEachShadowBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](SdlGpuRendererBackend& backend) { GpuShadow::ExpectAFarCascadeToShadowUpToTheDistanceAndNoFurther(backend); });
    }

    TEST(SdlGpuShadowPixelTest, ACasterHighAboveTheViewStillCastsIntoItsCascade) {
        ForEachShadowBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](SdlGpuRendererBackend& backend) { GpuShadow::ExpectACasterHighAboveTheViewToCastIntoItsCascade(backend); });
    }

}  // namespace BECore::Tests
