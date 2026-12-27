#include <Common/GpuMotionCases.h>
#include <Common/GpuTemporalCases.h>
#include <Vulkan/VulkanTestSupport.h>

namespace BECore::Tests {

    namespace {

        void ForEachTemporalBackend(FunctionRef<void(VulkanRendererBackend& backend)> body) {
            ForEachOffscreenBackend(GpuMotion::kWidth, GpuMotion::kHeight, body);
        }

    }  // namespace

    TEST(VulkanGpuTemporalPixelTest, TheCameraMovesEverySurfaceByItsDistance) {
        ForEachTemporalBackend([](VulkanRendererBackend& backend) { GpuMotion::ExpectTheCameraToMoveEverySurfaceByItsDistance(backend); });
    }

    TEST(VulkanGpuTemporalPixelTest, AMovedBarHasItsOwnMotion) {
        ForEachTemporalBackend([](VulkanRendererBackend& backend) { GpuMotion::ExpectAMovedBarToHaveItsOwnMotion(backend); });
    }

    TEST(VulkanGpuTemporalPixelTest, AHiddenMeshWritesNoMotion) {
        ForEachTemporalBackend([](VulkanRendererBackend& backend) { GpuMotion::ExpectAHiddenMeshToWriteNoMotion(backend); });
    }

    TEST(VulkanGpuTemporalPixelTest, AFrontCulledMeshWritesTheMotionOfTheFaceItShows) {
        ForEachTemporalBackend([](VulkanRendererBackend& backend) { GpuMotion::ExpectAFrontCulledMeshToWriteTheMotionOfTheFaceItShows(backend); });
    }

    TEST(VulkanGpuTemporalPixelTest, ASkinnedBendMovesEachHeightByItsShare) {
        ForEachTemporalBackend([](VulkanRendererBackend& backend) { GpuMotion::ExpectASkinnedBendToMoveEachHeightByItsShare(backend); });
    }

    TEST(VulkanGpuTemporalPixelTest, ASwayingSetHasTheWindsMotion) {
        ForEachTemporalBackend([](VulkanRendererBackend& backend) { GpuMotion::ExpectASwayingSetToHaveTheWindsMotion(backend); });
    }

    TEST(VulkanGpuTemporalPixelTest, ParticlesAndSeeThroughMeshesAreReactive) {
        ForEachTemporalBackend([](VulkanRendererBackend& backend) { GpuMotion::ExpectParticlesAndSeeThroughMeshesToBeReactive(backend); });
    }

    TEST(VulkanGpuTemporalPixelTest, ASlantedEdgeGetsIntermediateLevels) {
        ForEachTemporalBackend([](VulkanRendererBackend& backend) { GpuTemporal::ExpectASlantedEdgeToGetIntermediateLevels(backend); });
    }

    TEST(VulkanGpuTemporalPixelTest, AThinBarHoldsUnderASlowPan) {
        ForEachTemporalBackend([](VulkanRendererBackend& backend) { GpuTemporal::ExpectAThinBarToHoldUnderASlowPan(backend); });
    }

    TEST(VulkanGpuTemporalPixelTest, AFastBarLeavesNoTrail) {
        ForEachTemporalBackend([](VulkanRendererBackend& backend) { GpuTemporal::ExpectAFastBarToLeaveNoTrail(backend); });
    }

    TEST(VulkanGpuTemporalPixelTest, UncoveredBackgroundIsFresh) {
        ForEachTemporalBackend([](VulkanRendererBackend& backend) { GpuTemporal::ExpectUncoveredBackgroundToBeFresh(backend); });
    }

    TEST(VulkanGpuTemporalPixelTest, AColorChangeIsFollowed) {
        ForEachTemporalBackend([](VulkanRendererBackend& backend) { GpuTemporal::ExpectAColorChangeToBeFollowed(backend); });
    }

    TEST(VulkanGpuTemporalPixelTest, MomentsAreRepeatable) {
        ForEachTemporalBackend([](VulkanRendererBackend& backend) { GpuTemporal::ExpectMomentsToBeRepeatable(backend); });
    }

}  // namespace BECore::Tests
