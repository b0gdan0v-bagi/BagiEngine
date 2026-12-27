#include <Common/GpuPbrCases.h>
#include <CoreVulkan/VulkanRendererBackend.h>
#include <Vulkan/VulkanTestSupport.h>

namespace BECore::Tests {

    namespace {

        void ForEachPbrBackend(FunctionRef<void(VulkanRendererBackend&)> body) {
            ForEachOffscreenBackend(GpuPbr::kWidth, GpuPbr::kHeight, body);
        }

    }  // namespace

    TEST(VulkanGpuPbrPixelTest, AnEmissiveMaterialAddsItsColor) {
        ForEachPbrBackend([](VulkanRendererBackend& backend) { GpuPbr::ExpectAnEmissiveMaterialToAddItsColor(backend); });
    }

    TEST(VulkanGpuPbrPixelTest, MetallicTakesTheDiffuseDownToTheAmbientTerm) {
        ForEachPbrBackend([](VulkanRendererBackend& backend) { GpuPbr::ExpectMetallicToTakeTheDiffuseDownToTheAmbientTerm(backend); });
    }

    TEST(VulkanGpuPbrPixelTest, EachInstanceOfADrawTakesItsOwnFactors) {
        ForEachPbrBackend([](VulkanRendererBackend& backend) { GpuPbr::ExpectEachInstanceOfADrawToTakeItsOwnFactors(backend); });
    }

    TEST(VulkanGpuPbrPixelTest, TheFactorsReachPlainSurfaceAndSkinnedInstances) {
        ForEachPbrBackend([](VulkanRendererBackend& backend) { GpuPbr::ExpectTheFactorsToReachPlainSurfaceAndSkinnedInstances(backend); });
    }

    TEST(VulkanGpuPbrPixelTest, TheSunsHighlightPeaksWhereTheHalfVectorMeetsTheNormal) {
        ForEachPbrBackend([](VulkanRendererBackend& backend) { GpuPbr::ExpectTheSunsHighlightToPeakWhereTheHalfVectorMeetsTheNormal(backend); });
    }

    TEST(VulkanGpuPbrPixelTest, AMetalTintsItsHighlightAndItsAmbientAndHasNoDiffuse) {
        ForEachPbrBackend([](VulkanRendererBackend& backend) { GpuPbr::ExpectAMetalToTintItsHighlightAndItsAmbientAndHaveNoDiffuse(backend); });
    }

    TEST(VulkanGpuPbrPixelTest, TheHighlightFollowsTheCamera) {
        ForEachPbrBackend([](VulkanRendererBackend& backend) { GpuPbr::ExpectTheHighlightToFollowTheCamera(backend); });
    }

    TEST(VulkanGpuPbrPixelTest, ALocalLampGivesAHighlightThatItsConeMultiplies) {
        ForEachPbrBackend([](VulkanRendererBackend& backend) { GpuPbr::ExpectALocalLampToGiveAHighlightThatItsConeMultiplies(backend); });
    }

    TEST(VulkanGpuPbrPixelTest, AShadowTakesTheSunsHighlightAndKeepsTheAmbientSpecular) {
        ForEachPbrBackend([](VulkanRendererBackend& backend) { GpuPbr::ExpectAShadowToTakeTheSunsHighlightAndKeepTheAmbientSpecular(backend); });
    }

    TEST(VulkanGpuPbrPixelTest, NormalMappedAndSkinnedMeshesRespondWithTheirOwnNormal) {
        ForEachPbrBackend([](VulkanRendererBackend& backend) { GpuPbr::ExpectNormalMappedAndSkinnedMeshesToRespondWithTheirOwnNormal(backend); });
    }

    TEST(VulkanGpuPbrPixelTest, ABackFaceRespondsWithTheNormalTurnedRound) {
        ForEachPbrBackend([](VulkanRendererBackend& backend) { GpuPbr::ExpectABackFaceToRespondWithTheNormalTurnedRound(backend); });
    }

    TEST(VulkanGpuPbrPixelTest, AMetallicRoughnessMapTakesTheFactorsOfItsTexels) {
        ForEachPbrBackend([](VulkanRendererBackend& backend) { GpuPbr::ExpectAMetallicRoughnessMapToTakeTheFactorsOfItsTexels(backend); });
    }

    TEST(VulkanGpuPbrPixelTest, TheOcclusionMapDimsTheAmbientLightAlone) {
        ForEachPbrBackend([](VulkanRendererBackend& backend) { GpuPbr::ExpectTheOcclusionMapToDimTheAmbientLightAlone(backend); });
    }

    TEST(VulkanGpuPbrPixelTest, TheEmissiveMapMultipliesTheFactorPerChannel) {
        ForEachPbrBackend([](VulkanRendererBackend& backend) { GpuPbr::ExpectTheEmissiveMapToMultiplyTheFactorPerChannel(backend); });
    }

    TEST(VulkanGpuPbrPixelTest, EveryMapWorksBesideTheShadowMapAndOnASkinnedInstance) {
        ForEachPbrBackend([](VulkanRendererBackend& backend) { GpuPbr::ExpectEveryMapToWorkBesideTheShadowMapAndOnASkinnedInstance(backend); });
    }

    TEST(VulkanGpuPbrPixelTest, InstancesWithDifferentMapsShowTheirOwn) {
        ForEachPbrBackend([](VulkanRendererBackend& backend) { GpuPbr::ExpectInstancesWithDifferentMapsToShowTheirOwn(backend); });
    }

    TEST(VulkanGpuPbrPixelTest, ASharpHighlightAboveTheHalfRangeStaysWhite) {
        ForEachPbrBackend([](VulkanRendererBackend& backend) { GpuPbr::ExpectASharpHighlightAboveTheHalfRangeToStayWhite(backend); });
    }

    TEST(VulkanGpuPbrPixelTest, WhatPassesTheHalfRangeStaysWhiteUnderBloom) {
        ForEachPbrBackend([](VulkanRendererBackend& backend) { GpuPbr::ExpectWhatPassesTheHalfRangeToStayWhiteUnderBloom(backend); });
    }

    TEST(VulkanGpuPbrPixelTest, AFlattenedMeshShowsTheAmbientLight) {
        ForEachPbrBackend([](VulkanRendererBackend& backend) { GpuPbr::ExpectAFlattenedMeshToShowTheAmbientLight(backend); });
    }

}  // namespace BECore::Tests
