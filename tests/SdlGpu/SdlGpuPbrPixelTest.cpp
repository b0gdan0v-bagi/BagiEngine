#include <Common/GpuPbrCases.h>
#include <SdlGpu/SdlGpuTestSupport.h>

namespace BECore::Tests {

    namespace {

        void ForEachPbrBackend(FunctionRef<void(SdlGpuRendererBackend&)> body) {
            ForEachSdlGpuBackend(GpuPbr::kWidth, GpuPbr::kHeight, [&body](SdlGpuRendererBackend& backend, SdlGpuDriver) { body(backend); });
        }

    }  // namespace

    TEST(SdlGpuPbrPixelTest, AnEmissiveMaterialAddsItsColor) {
        ForEachPbrBackend([](SdlGpuRendererBackend& backend) { GpuPbr::ExpectAnEmissiveMaterialToAddItsColor(backend); });
    }

    TEST(SdlGpuPbrPixelTest, MetallicTakesTheDiffuseDownToTheAmbientTerm) {
        ForEachPbrBackend([](SdlGpuRendererBackend& backend) { GpuPbr::ExpectMetallicToTakeTheDiffuseDownToTheAmbientTerm(backend); });
    }

    TEST(SdlGpuPbrPixelTest, EachInstanceOfADrawTakesItsOwnFactors) {
        ForEachPbrBackend([](SdlGpuRendererBackend& backend) { GpuPbr::ExpectEachInstanceOfADrawToTakeItsOwnFactors(backend); });
    }

    TEST(SdlGpuPbrPixelTest, TheFactorsReachPlainSurfaceAndSkinnedInstances) {
        ForEachPbrBackend([](SdlGpuRendererBackend& backend) { GpuPbr::ExpectTheFactorsToReachPlainSurfaceAndSkinnedInstances(backend); });
    }

    TEST(SdlGpuPbrPixelTest, TheSunsHighlightPeaksWhereTheHalfVectorMeetsTheNormal) {
        ForEachPbrBackend([](SdlGpuRendererBackend& backend) { GpuPbr::ExpectTheSunsHighlightToPeakWhereTheHalfVectorMeetsTheNormal(backend); });
    }

    TEST(SdlGpuPbrPixelTest, AMetalTintsItsHighlightAndItsAmbientAndHasNoDiffuse) {
        ForEachPbrBackend([](SdlGpuRendererBackend& backend) { GpuPbr::ExpectAMetalToTintItsHighlightAndItsAmbientAndHaveNoDiffuse(backend); });
    }

    TEST(SdlGpuPbrPixelTest, TheHighlightFollowsTheCamera) {
        ForEachPbrBackend([](SdlGpuRendererBackend& backend) { GpuPbr::ExpectTheHighlightToFollowTheCamera(backend); });
    }

    TEST(SdlGpuPbrPixelTest, ALocalLampGivesAHighlightThatItsConeMultiplies) {
        ForEachPbrBackend([](SdlGpuRendererBackend& backend) { GpuPbr::ExpectALocalLampToGiveAHighlightThatItsConeMultiplies(backend); });
    }

    TEST(SdlGpuPbrPixelTest, AShadowTakesTheSunsHighlightAndKeepsTheAmbientSpecular) {
        ForEachPbrBackend([](SdlGpuRendererBackend& backend) { GpuPbr::ExpectAShadowToTakeTheSunsHighlightAndKeepTheAmbientSpecular(backend); });
    }

    TEST(SdlGpuPbrPixelTest, NormalMappedAndSkinnedMeshesRespondWithTheirOwnNormal) {
        ForEachPbrBackend([](SdlGpuRendererBackend& backend) { GpuPbr::ExpectNormalMappedAndSkinnedMeshesToRespondWithTheirOwnNormal(backend); });
    }

    TEST(SdlGpuPbrPixelTest, ABackFaceRespondsWithTheNormalTurnedRound) {
        ForEachPbrBackend([](SdlGpuRendererBackend& backend) { GpuPbr::ExpectABackFaceToRespondWithTheNormalTurnedRound(backend); });
    }

    TEST(SdlGpuPbrPixelTest, AMetallicRoughnessMapTakesTheFactorsOfItsTexels) {
        ForEachPbrBackend([](SdlGpuRendererBackend& backend) { GpuPbr::ExpectAMetallicRoughnessMapToTakeTheFactorsOfItsTexels(backend); });
    }

    TEST(SdlGpuPbrPixelTest, TheOcclusionMapDimsTheAmbientLightAlone) {
        ForEachPbrBackend([](SdlGpuRendererBackend& backend) { GpuPbr::ExpectTheOcclusionMapToDimTheAmbientLightAlone(backend); });
    }

    TEST(SdlGpuPbrPixelTest, TheEmissiveMapMultipliesTheFactorPerChannel) {
        ForEachPbrBackend([](SdlGpuRendererBackend& backend) { GpuPbr::ExpectTheEmissiveMapToMultiplyTheFactorPerChannel(backend); });
    }

    TEST(SdlGpuPbrPixelTest, EveryMapWorksBesideTheShadowMapAndOnASkinnedInstance) {
        ForEachPbrBackend([](SdlGpuRendererBackend& backend) { GpuPbr::ExpectEveryMapToWorkBesideTheShadowMapAndOnASkinnedInstance(backend); });
    }

    TEST(SdlGpuPbrPixelTest, InstancesWithDifferentMapsShowTheirOwn) {
        ForEachPbrBackend([](SdlGpuRendererBackend& backend) { GpuPbr::ExpectInstancesWithDifferentMapsToShowTheirOwn(backend); });
    }

    TEST(SdlGpuPbrPixelTest, ASharpHighlightAboveTheHalfRangeStaysWhite) {
        ForEachPbrBackend([](SdlGpuRendererBackend& backend) { GpuPbr::ExpectASharpHighlightAboveTheHalfRangeToStayWhite(backend); });
    }

    TEST(SdlGpuPbrPixelTest, WhatPassesTheHalfRangeStaysWhiteUnderBloom) {
        ForEachPbrBackend([](SdlGpuRendererBackend& backend) { GpuPbr::ExpectWhatPassesTheHalfRangeToStayWhiteUnderBloom(backend); });
    }

    TEST(SdlGpuPbrPixelTest, AFlattenedMeshShowsTheAmbientLight) {
        ForEachPbrBackend([](SdlGpuRendererBackend& backend) { GpuPbr::ExpectAFlattenedMeshToShowTheAmbientLight(backend); });
    }

}  // namespace BECore::Tests
