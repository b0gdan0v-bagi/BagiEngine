#include <Common/GpuCases/GpuTestBackend.h>
#include <Common/GpuPbrCases.h>

namespace BECore::Tests {

    namespace {

        void ForEachPbrBackend(FunctionRef<void(IRenderer&)> body) {
            GpuBackend::ForEach(GpuPbr::kWidth, GpuPbr::kHeight, body);
        }

    }  // namespace

    TEST(BE_GPU_SUITE(PbrPixelTest), AnEmissiveMaterialAddsItsColor) {
        ForEachPbrBackend([](IRenderer& backend) { GpuPbr::ExpectAnEmissiveMaterialToAddItsColor(backend); });
    }

    TEST(BE_GPU_SUITE(PbrPixelTest), MetallicTakesTheDiffuseDownToTheAmbientTerm) {
        ForEachPbrBackend([](IRenderer& backend) { GpuPbr::ExpectMetallicToTakeTheDiffuseDownToTheAmbientTerm(backend); });
    }

    TEST(BE_GPU_SUITE(PbrPixelTest), EachInstanceOfADrawTakesItsOwnFactors) {
        ForEachPbrBackend([](IRenderer& backend) { GpuPbr::ExpectEachInstanceOfADrawToTakeItsOwnFactors(backend); });
    }

    TEST(BE_GPU_SUITE(PbrPixelTest), TheFactorsReachPlainSurfaceAndSkinnedInstances) {
        ForEachPbrBackend([](IRenderer& backend) { GpuPbr::ExpectTheFactorsToReachPlainSurfaceAndSkinnedInstances(backend); });
    }

    TEST(BE_GPU_SUITE(PbrPixelTest), TheSunsHighlightPeaksWhereTheHalfVectorMeetsTheNormal) {
        ForEachPbrBackend([](IRenderer& backend) { GpuPbr::ExpectTheSunsHighlightToPeakWhereTheHalfVectorMeetsTheNormal(backend); });
    }

    TEST(BE_GPU_SUITE(PbrPixelTest), AMetalTintsItsHighlightAndItsAmbientAndHasNoDiffuse) {
        ForEachPbrBackend([](IRenderer& backend) { GpuPbr::ExpectAMetalToTintItsHighlightAndItsAmbientAndHaveNoDiffuse(backend); });
    }

    TEST(BE_GPU_SUITE(PbrPixelTest), TheHighlightFollowsTheCamera) {
        ForEachPbrBackend([](IRenderer& backend) { GpuPbr::ExpectTheHighlightToFollowTheCamera(backend); });
    }

    TEST(BE_GPU_SUITE(PbrPixelTest), ALocalLampGivesAHighlightThatItsConeMultiplies) {
        ForEachPbrBackend([](IRenderer& backend) { GpuPbr::ExpectALocalLampToGiveAHighlightThatItsConeMultiplies(backend); });
    }

    TEST(BE_GPU_SUITE(PbrPixelTest), AShadowTakesTheSunsHighlightAndKeepsTheAmbientSpecular) {
        ForEachPbrBackend([](IRenderer& backend) { GpuPbr::ExpectAShadowToTakeTheSunsHighlightAndKeepTheAmbientSpecular(backend); });
    }

    TEST(BE_GPU_SUITE(PbrPixelTest), NormalMappedAndSkinnedMeshesRespondWithTheirOwnNormal) {
        ForEachPbrBackend([](IRenderer& backend) { GpuPbr::ExpectNormalMappedAndSkinnedMeshesToRespondWithTheirOwnNormal(backend); });
    }

    TEST(BE_GPU_SUITE(PbrPixelTest), ABackFaceRespondsWithTheNormalTurnedRound) {
        ForEachPbrBackend([](IRenderer& backend) { GpuPbr::ExpectABackFaceToRespondWithTheNormalTurnedRound(backend); });
    }

    TEST(BE_GPU_SUITE(PbrPixelTest), AMetallicRoughnessMapTakesTheFactorsOfItsTexels) {
        ForEachPbrBackend([](IRenderer& backend) { GpuPbr::ExpectAMetallicRoughnessMapToTakeTheFactorsOfItsTexels(backend); });
    }

    TEST(BE_GPU_SUITE(PbrPixelTest), TheOcclusionMapDimsTheAmbientLightAlone) {
        ForEachPbrBackend([](IRenderer& backend) { GpuPbr::ExpectTheOcclusionMapToDimTheAmbientLightAlone(backend); });
    }

    TEST(BE_GPU_SUITE(PbrPixelTest), TheEmissiveMapMultipliesTheFactorPerChannel) {
        ForEachPbrBackend([](IRenderer& backend) { GpuPbr::ExpectTheEmissiveMapToMultiplyTheFactorPerChannel(backend); });
    }

    TEST(BE_GPU_SUITE(PbrPixelTest), EveryMapWorksBesideTheShadowMapAndOnASkinnedInstance) {
        ForEachPbrBackend([](IRenderer& backend) { GpuPbr::ExpectEveryMapToWorkBesideTheShadowMapAndOnASkinnedInstance(backend); });
    }

    TEST(BE_GPU_SUITE(PbrPixelTest), InstancesWithDifferentMapsShowTheirOwn) {
        ForEachPbrBackend([](IRenderer& backend) { GpuPbr::ExpectInstancesWithDifferentMapsToShowTheirOwn(backend); });
    }

    TEST(BE_GPU_SUITE(PbrPixelTest), ASharpHighlightAboveTheHalfRangeStaysWhite) {
        ForEachPbrBackend([](IRenderer& backend) { GpuPbr::ExpectASharpHighlightAboveTheHalfRangeToStayWhite(backend); });
    }

    TEST(BE_GPU_SUITE(PbrPixelTest), WhatPassesTheHalfRangeStaysWhiteUnderBloom) {
        ForEachPbrBackend([](IRenderer& backend) { GpuPbr::ExpectWhatPassesTheHalfRangeToStayWhiteUnderBloom(backend); });
    }

    TEST(BE_GPU_SUITE(PbrPixelTest), AFlattenedMeshShowsTheAmbientLight) {
        ForEachPbrBackend([](IRenderer& backend) { GpuPbr::ExpectAFlattenedMeshToShowTheAmbientLight(backend); });
    }

}  // namespace BECore::Tests
