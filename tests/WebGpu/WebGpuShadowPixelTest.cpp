#include <Common/GpuShadowCases.h>
#include <WebGpu/WebGpuTestSupport.h>

// Depth-only passes and sampled depth on the WebGPU backend: the pictures of the other GPU backends

namespace BECore::Tests {

    namespace {

        void WithShadowBackend(FunctionRef<void(WebGpuRendererBackend& backend)> body) {
            WithWebGpuBackend(GpuShadow::kSize, GpuShadow::kSize, body);
        }

        void WithSceneBackend(FunctionRef<void(WebGpuRendererBackend& backend)> body) {
            WithWebGpuBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, body);
        }

    }  // namespace

    TEST(WebGpuShadowPixelTest, WhatADepthOnlyPassPutIntoTheMapIsDarkAndTheRestLit) {
        WithShadowBackend([](WebGpuRendererBackend& backend) { GpuShadow::ExpectTheMapOfADepthOnlyPassToDarkenWhatItCovers(backend); });
    }

    TEST(WebGpuShadowPixelTest, AShadowEdgeMovedByAPartOfATexelGivesTheShareInBetween) {
        WithShadowBackend([](WebGpuRendererBackend& backend) { GpuShadow::ExpectAShadowEdgeToSoftenByThePartOfATexelItCrosses(backend); });
    }

    TEST(WebGpuShadowPixelTest, TheBiasGrowsWhereTheLightMeetsTheSurfaceAtASlant) {
        WithShadowBackend([](WebGpuRendererBackend& backend) { GpuShadow::ExpectTheBiasToGrowWithTheSlant(backend); });
    }

    TEST(WebGpuShadowPixelTest, ADepthTextureOfAColorPassIsSampledAndLoadedAgain) {
        WithShadowBackend([](WebGpuRendererBackend& backend) { GpuShadow::ExpectADepthTextureOfAColorPassToBeSampledAndLoadedAgain(backend, kWebGpuFramesInFlight); });
    }

    TEST(WebGpuShadowPixelTest, AMapIsSampledOverManyFramesAndReplacedWhileTheyAreInFlight) {
        WithShadowBackend([](WebGpuRendererBackend& backend) { GpuShadow::ExpectAMapToBeSampledOverManyFramesAndReplaced(backend, kWebGpuFramesInFlight); });
    }

    TEST(WebGpuShadowPixelTest, AMapNothingWroteOrTheAttachmentOfThePassIsNotSampled) {
        WithShadowBackend([](WebGpuRendererBackend& backend) { GpuShadow::ExpectAMapNothingWroteOrAnAttachmentNotToBeSampled(backend); });
    }

    TEST(WebGpuShadowPixelTest, RendererThreeDCastsTheShadowOfACubeOntoTheFloorAndLeavesTheRestAsItWas) {
        WithSceneBackend([](WebGpuRendererBackend& backend) { GpuShadow::ExpectRendererThreeDToCastTheShadowOfACube(backend); });
    }

    TEST(WebGpuShadowPixelTest, RendererThreeDCastsAShadowUnderALightStraightDown) {
        WithSceneBackend([](WebGpuRendererBackend& backend) { GpuShadow::ExpectRendererThreeDToCastAShadowStraightDown(backend); });
    }

    TEST(WebGpuShadowPixelTest, CascadesShadowTheFloorAsOneMapDoesFromWhicheverTile) {
        WithSceneBackend([](WebGpuRendererBackend& backend) { GpuShadow::ExpectCascadesToShadowTheFloorAsOneMapDoes(backend); });
    }

    TEST(WebGpuShadowPixelTest, AFarCascadeCastsAShadowUpToTheDistanceAndNoneIsSeenPastIt) {
        WithSceneBackend([](WebGpuRendererBackend& backend) { GpuShadow::ExpectAFarCascadeToShadowUpToTheDistanceAndNoFurther(backend); });
    }

    TEST(WebGpuShadowPixelTest, ACasterHighAboveTheViewStillCastsIntoItsCascade) {
        WithSceneBackend([](WebGpuRendererBackend& backend) { GpuShadow::ExpectACasterHighAboveTheViewToCastIntoItsCascade(backend); });
    }

}  // namespace BECore::Tests
