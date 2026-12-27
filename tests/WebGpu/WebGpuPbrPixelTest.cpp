#include <Common/GpuPbrCases.h>
#include <WebGpu/WebGpuTestSupport.h>

// The metallic-roughness model of Renderer3D on the WebGPU backend: the pictures of the other GPU backends

namespace BECore::Tests {

    namespace {

        void WithPbrBackend(FunctionRef<void(WebGpuRendererBackend& backend)> body) {
            WithWebGpuBackend(GpuPbr::kWidth, GpuPbr::kHeight, body);
        }

    }  // namespace

    TEST(WebGpuPbrPixelTest, AnEmissiveMaterialAddsItsColor) {
        WithPbrBackend([](WebGpuRendererBackend& backend) { GpuPbr::ExpectAnEmissiveMaterialToAddItsColor(backend); });
    }

    TEST(WebGpuPbrPixelTest, MetallicTakesTheDiffuseDownToTheAmbientTerm) {
        WithPbrBackend([](WebGpuRendererBackend& backend) { GpuPbr::ExpectMetallicToTakeTheDiffuseDownToTheAmbientTerm(backend); });
    }

    TEST(WebGpuPbrPixelTest, EachInstanceOfADrawTakesItsOwnFactors) {
        WithPbrBackend([](WebGpuRendererBackend& backend) { GpuPbr::ExpectEachInstanceOfADrawToTakeItsOwnFactors(backend); });
    }

    TEST(WebGpuPbrPixelTest, TheFactorsReachPlainSurfaceAndSkinnedInstances) {
        WithPbrBackend([](WebGpuRendererBackend& backend) { GpuPbr::ExpectTheFactorsToReachPlainSurfaceAndSkinnedInstances(backend); });
    }

    TEST(WebGpuPbrPixelTest, TheSunsHighlightPeaksWhereTheHalfVectorMeetsTheNormal) {
        WithPbrBackend([](WebGpuRendererBackend& backend) { GpuPbr::ExpectTheSunsHighlightToPeakWhereTheHalfVectorMeetsTheNormal(backend); });
    }

    TEST(WebGpuPbrPixelTest, AMetalTintsItsHighlightAndItsAmbientAndHasNoDiffuse) {
        WithPbrBackend([](WebGpuRendererBackend& backend) { GpuPbr::ExpectAMetalToTintItsHighlightAndItsAmbientAndHaveNoDiffuse(backend); });
    }

    TEST(WebGpuPbrPixelTest, TheHighlightFollowsTheCamera) {
        WithPbrBackend([](WebGpuRendererBackend& backend) { GpuPbr::ExpectTheHighlightToFollowTheCamera(backend); });
    }

    TEST(WebGpuPbrPixelTest, ALocalLampGivesAHighlightThatItsConeMultiplies) {
        WithPbrBackend([](WebGpuRendererBackend& backend) { GpuPbr::ExpectALocalLampToGiveAHighlightThatItsConeMultiplies(backend); });
    }

    TEST(WebGpuPbrPixelTest, AShadowTakesTheSunsHighlightAndKeepsTheAmbientSpecular) {
        WithPbrBackend([](WebGpuRendererBackend& backend) { GpuPbr::ExpectAShadowToTakeTheSunsHighlightAndKeepTheAmbientSpecular(backend); });
    }

    TEST(WebGpuPbrPixelTest, NormalMappedAndSkinnedMeshesRespondWithTheirOwnNormal) {
        WithPbrBackend([](WebGpuRendererBackend& backend) { GpuPbr::ExpectNormalMappedAndSkinnedMeshesToRespondWithTheirOwnNormal(backend); });
    }

    TEST(WebGpuPbrPixelTest, ABackFaceRespondsWithTheNormalTurnedRound) {
        WithPbrBackend([](WebGpuRendererBackend& backend) { GpuPbr::ExpectABackFaceToRespondWithTheNormalTurnedRound(backend); });
    }

    TEST(WebGpuPbrPixelTest, AMetallicRoughnessMapTakesTheFactorsOfItsTexels) {
        WithPbrBackend([](WebGpuRendererBackend& backend) { GpuPbr::ExpectAMetallicRoughnessMapToTakeTheFactorsOfItsTexels(backend); });
    }

    TEST(WebGpuPbrPixelTest, TheOcclusionMapDimsTheAmbientLightAlone) {
        WithPbrBackend([](WebGpuRendererBackend& backend) { GpuPbr::ExpectTheOcclusionMapToDimTheAmbientLightAlone(backend); });
    }

    TEST(WebGpuPbrPixelTest, TheEmissiveMapMultipliesTheFactorPerChannel) {
        WithPbrBackend([](WebGpuRendererBackend& backend) { GpuPbr::ExpectTheEmissiveMapToMultiplyTheFactorPerChannel(backend); });
    }

    TEST(WebGpuPbrPixelTest, EveryMapWorksBesideTheShadowMapAndOnASkinnedInstance) {
        WithPbrBackend([](WebGpuRendererBackend& backend) { GpuPbr::ExpectEveryMapToWorkBesideTheShadowMapAndOnASkinnedInstance(backend); });
    }

    TEST(WebGpuPbrPixelTest, InstancesWithDifferentMapsShowTheirOwn) {
        WithPbrBackend([](WebGpuRendererBackend& backend) { GpuPbr::ExpectInstancesWithDifferentMapsToShowTheirOwn(backend); });
    }

    TEST(WebGpuPbrPixelTest, ASharpHighlightAboveTheHalfRangeStaysWhite) {
        WithPbrBackend([](WebGpuRendererBackend& backend) { GpuPbr::ExpectASharpHighlightAboveTheHalfRangeToStayWhite(backend); });
    }

    TEST(WebGpuPbrPixelTest, WhatPassesTheHalfRangeStaysWhiteUnderBloom) {
        WithPbrBackend([](WebGpuRendererBackend& backend) { GpuPbr::ExpectWhatPassesTheHalfRangeToStayWhiteUnderBloom(backend); });
    }

    TEST(WebGpuPbrPixelTest, AFlattenedMeshShowsTheAmbientLight) {
        WithPbrBackend([](WebGpuRendererBackend& backend) { GpuPbr::ExpectAFlattenedMeshToShowTheAmbientLight(backend); });
    }

}  // namespace BECore::Tests
