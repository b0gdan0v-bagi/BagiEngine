#include <Common/GpuPbrCases.h>
#include <WebGl/WebGlTestSupport.h>

// The metallic-roughness model of Renderer3D on the WebGL backend: the pictures of the other GPU backends

namespace BECore::Tests {

    namespace {

        void WithPbrBackend(FunctionRef<void(WebGlRendererBackend& backend)> body) {
            WithWebGlBackend(GpuPbr::kWidth, GpuPbr::kHeight, body);
        }

    }  // namespace

    TEST(WebGlPbrPixelTest, AnEmissiveMaterialAddsItsColor) {
        WithPbrBackend([](WebGlRendererBackend& backend) { GpuPbr::ExpectAnEmissiveMaterialToAddItsColor(backend); });
    }

    TEST(WebGlPbrPixelTest, MetallicTakesTheDiffuseDownToTheAmbientTerm) {
        WithPbrBackend([](WebGlRendererBackend& backend) { GpuPbr::ExpectMetallicToTakeTheDiffuseDownToTheAmbientTerm(backend); });
    }

    TEST(WebGlPbrPixelTest, EachInstanceOfADrawTakesItsOwnFactors) {
        WithPbrBackend([](WebGlRendererBackend& backend) { GpuPbr::ExpectEachInstanceOfADrawToTakeItsOwnFactors(backend); });
    }

    TEST(WebGlPbrPixelTest, TheFactorsReachPlainSurfaceAndSkinnedInstances) {
        WithPbrBackend([](WebGlRendererBackend& backend) { GpuPbr::ExpectTheFactorsToReachPlainSurfaceAndSkinnedInstances(backend); });
    }

    TEST(WebGlPbrPixelTest, TheSunsHighlightPeaksWhereTheHalfVectorMeetsTheNormal) {
        WithPbrBackend([](WebGlRendererBackend& backend) { GpuPbr::ExpectTheSunsHighlightToPeakWhereTheHalfVectorMeetsTheNormal(backend); });
    }

    TEST(WebGlPbrPixelTest, AMetalTintsItsHighlightAndItsAmbientAndHasNoDiffuse) {
        WithPbrBackend([](WebGlRendererBackend& backend) { GpuPbr::ExpectAMetalToTintItsHighlightAndItsAmbientAndHaveNoDiffuse(backend); });
    }

    TEST(WebGlPbrPixelTest, TheHighlightFollowsTheCamera) {
        WithPbrBackend([](WebGlRendererBackend& backend) { GpuPbr::ExpectTheHighlightToFollowTheCamera(backend); });
    }

    TEST(WebGlPbrPixelTest, ALocalLampGivesAHighlightThatItsConeMultiplies) {
        WithPbrBackend([](WebGlRendererBackend& backend) { GpuPbr::ExpectALocalLampToGiveAHighlightThatItsConeMultiplies(backend); });
    }

    TEST(WebGlPbrPixelTest, AShadowTakesTheSunsHighlightAndKeepsTheAmbientSpecular) {
        WithPbrBackend([](WebGlRendererBackend& backend) { GpuPbr::ExpectAShadowToTakeTheSunsHighlightAndKeepTheAmbientSpecular(backend); });
    }

    TEST(WebGlPbrPixelTest, NormalMappedAndSkinnedMeshesRespondWithTheirOwnNormal) {
        WithPbrBackend([](WebGlRendererBackend& backend) { GpuPbr::ExpectNormalMappedAndSkinnedMeshesToRespondWithTheirOwnNormal(backend); });
    }

    TEST(WebGlPbrPixelTest, ABackFaceRespondsWithTheNormalTurnedRound) {
        WithPbrBackend([](WebGlRendererBackend& backend) { GpuPbr::ExpectABackFaceToRespondWithTheNormalTurnedRound(backend); });
    }

    TEST(WebGlPbrPixelTest, AMetallicRoughnessMapTakesTheFactorsOfItsTexels) {
        WithPbrBackend([](WebGlRendererBackend& backend) { GpuPbr::ExpectAMetallicRoughnessMapToTakeTheFactorsOfItsTexels(backend); });
    }

    TEST(WebGlPbrPixelTest, TheOcclusionMapDimsTheAmbientLightAlone) {
        WithPbrBackend([](WebGlRendererBackend& backend) { GpuPbr::ExpectTheOcclusionMapToDimTheAmbientLightAlone(backend); });
    }

    TEST(WebGlPbrPixelTest, TheEmissiveMapMultipliesTheFactorPerChannel) {
        WithPbrBackend([](WebGlRendererBackend& backend) { GpuPbr::ExpectTheEmissiveMapToMultiplyTheFactorPerChannel(backend); });
    }

    TEST(WebGlPbrPixelTest, EveryMapWorksBesideTheShadowMapAndOnASkinnedInstance) {
        WithPbrBackend([](WebGlRendererBackend& backend) { GpuPbr::ExpectEveryMapToWorkBesideTheShadowMapAndOnASkinnedInstance(backend); });
    }

    TEST(WebGlPbrPixelTest, InstancesWithDifferentMapsShowTheirOwn) {
        WithPbrBackend([](WebGlRendererBackend& backend) { GpuPbr::ExpectInstancesWithDifferentMapsToShowTheirOwn(backend); });
    }

    TEST(WebGlPbrPixelTest, ASharpHighlightAboveTheHalfRangeStaysWhite) {
        WithPbrBackend([](WebGlRendererBackend& backend) { GpuPbr::ExpectASharpHighlightAboveTheHalfRangeToStayWhite(backend); });
    }

    TEST(WebGlPbrPixelTest, WhatPassesTheHalfRangeStaysWhiteUnderBloom) {
        WithPbrBackend([](WebGlRendererBackend& backend) { GpuPbr::ExpectWhatPassesTheHalfRangeToStayWhiteUnderBloom(backend); });
    }

    TEST(WebGlPbrPixelTest, AFlattenedMeshShowsTheAmbientLight) {
        WithPbrBackend([](WebGlRendererBackend& backend) { GpuPbr::ExpectAFlattenedMeshToShowTheAmbientLight(backend); });
    }

}  // namespace BECore::Tests
