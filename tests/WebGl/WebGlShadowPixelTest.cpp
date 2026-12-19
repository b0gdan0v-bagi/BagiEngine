#include <Common/GpuShadowCases.h>
#include <WebGl/WebGlTestSupport.h>

// Depth-only passes and sampled depth on the WebGL backend: the pictures of the other GPU backends

namespace BECore::Tests {

    namespace {

        void WithShadowBackend(FunctionRef<void(WebGlRendererBackend& backend)> body) {
            WithWebGlBackend(GpuShadow::kSize, GpuShadow::kSize, body);
        }

        void WithSceneBackend(FunctionRef<void(WebGlRendererBackend& backend)> body) {
            WithWebGlBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, body);
        }

    }  // namespace

    TEST(WebGlShadowPixelTest, WhatADepthOnlyPassPutIntoTheMapIsDarkAndTheRestLit) {
        WithShadowBackend([](WebGlRendererBackend& backend) { GpuShadow::ExpectTheMapOfADepthOnlyPassToDarkenWhatItCovers(backend); });
    }

    TEST(WebGlShadowPixelTest, AShadowEdgeMovedByAPartOfATexelGivesTheShareInBetween) {
        WithShadowBackend([](WebGlRendererBackend& backend) { GpuShadow::ExpectAShadowEdgeToSoftenByThePartOfATexelItCrosses(backend); });
    }

    TEST(WebGlShadowPixelTest, TheBiasGrowsWhereTheLightMeetsTheSurfaceAtASlant) {
        WithShadowBackend([](WebGlRendererBackend& backend) { GpuShadow::ExpectTheBiasToGrowWithTheSlant(backend); });
    }

    TEST(WebGlShadowPixelTest, ADepthTextureOfAColorPassIsSampledAndLoadedAgain) {
        WithShadowBackend([](WebGlRendererBackend& backend) { GpuShadow::ExpectADepthTextureOfAColorPassToBeSampledAndLoadedAgain(backend, kWebGlFramesInFlight); });
    }

    TEST(WebGlShadowPixelTest, AMapIsSampledOverManyFramesAndReplacedWhileTheyAreInFlight) {
        WithShadowBackend([](WebGlRendererBackend& backend) { GpuShadow::ExpectAMapToBeSampledOverManyFramesAndReplaced(backend, kWebGlFramesInFlight); });
    }

    TEST(WebGlShadowPixelTest, AMapNothingWroteOrTheAttachmentOfThePassIsNotSampled) {
        WithShadowBackend([](WebGlRendererBackend& backend) { GpuShadow::ExpectAMapNothingWroteOrAnAttachmentNotToBeSampled(backend); });
    }

    TEST(WebGlShadowPixelTest, RendererThreeDCastsTheShadowOfACubeOntoTheFloorAndLeavesTheRestAsItWas) {
        WithSceneBackend([](WebGlRendererBackend& backend) { GpuShadow::ExpectRendererThreeDToCastTheShadowOfACube(backend); });
    }

    TEST(WebGlShadowPixelTest, RendererThreeDCastsAShadowUnderALightStraightDown) {
        WithSceneBackend([](WebGlRendererBackend& backend) { GpuShadow::ExpectRendererThreeDToCastAShadowStraightDown(backend); });
    }

    TEST(WebGlShadowPixelTest, CascadesShadowTheFloorAsOneMapDoesFromWhicheverTile) {
        WithSceneBackend([](WebGlRendererBackend& backend) { GpuShadow::ExpectCascadesToShadowTheFloorAsOneMapDoes(backend); });
    }

    TEST(WebGlShadowPixelTest, AFarCascadeCastsAShadowUpToTheDistanceAndNoneIsSeenPastIt) {
        WithSceneBackend([](WebGlRendererBackend& backend) { GpuShadow::ExpectAFarCascadeToShadowUpToTheDistanceAndNoFurther(backend); });
    }

    TEST(WebGlShadowPixelTest, ACasterHighAboveTheViewStillCastsIntoItsCascade) {
        WithSceneBackend([](WebGlRendererBackend& backend) { GpuShadow::ExpectACasterHighAboveTheViewToCastIntoItsCascade(backend); });
    }

}  // namespace BECore::Tests
