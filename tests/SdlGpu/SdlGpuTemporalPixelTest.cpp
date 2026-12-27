#include <Common/GpuMotionCases.h>
#include <Common/GpuTemporalCases.h>
#include <SdlGpu/SdlGpuTestSupport.h>

namespace BECore::Tests {

    namespace {

        void ForEachTemporalBackend(FunctionRef<void(SdlGpuRendererBackend&)> body) {
            ForEachSdlGpuBackend(GpuMotion::kWidth, GpuMotion::kHeight, [&body](SdlGpuRendererBackend& backend, SdlGpuDriver) { body(backend); });
        }

    }  // namespace

    TEST(SdlGpuTemporalPixelTest, TheCameraMovesEverySurfaceByItsDistance) {
        ForEachTemporalBackend([](SdlGpuRendererBackend& backend) { GpuMotion::ExpectTheCameraToMoveEverySurfaceByItsDistance(backend); });
    }

    TEST(SdlGpuTemporalPixelTest, AMovedBarHasItsOwnMotion) {
        ForEachTemporalBackend([](SdlGpuRendererBackend& backend) { GpuMotion::ExpectAMovedBarToHaveItsOwnMotion(backend); });
    }

    TEST(SdlGpuTemporalPixelTest, AHiddenMeshWritesNoMotion) {
        ForEachTemporalBackend([](SdlGpuRendererBackend& backend) { GpuMotion::ExpectAHiddenMeshToWriteNoMotion(backend); });
    }

    TEST(SdlGpuTemporalPixelTest, AFrontCulledMeshWritesTheMotionOfTheFaceItShows) {
        ForEachTemporalBackend([](SdlGpuRendererBackend& backend) { GpuMotion::ExpectAFrontCulledMeshToWriteTheMotionOfTheFaceItShows(backend); });
    }

    TEST(SdlGpuTemporalPixelTest, ASkinnedBendMovesEachHeightByItsShare) {
        ForEachTemporalBackend([](SdlGpuRendererBackend& backend) { GpuMotion::ExpectASkinnedBendToMoveEachHeightByItsShare(backend); });
    }

    TEST(SdlGpuTemporalPixelTest, ASwayingSetHasTheWindsMotion) {
        ForEachTemporalBackend([](SdlGpuRendererBackend& backend) { GpuMotion::ExpectASwayingSetToHaveTheWindsMotion(backend); });
    }

    TEST(SdlGpuTemporalPixelTest, ParticlesAndSeeThroughMeshesAreReactive) {
        ForEachTemporalBackend([](SdlGpuRendererBackend& backend) { GpuMotion::ExpectParticlesAndSeeThroughMeshesToBeReactive(backend); });
    }

    TEST(SdlGpuTemporalPixelTest, ASlantedEdgeGetsIntermediateLevels) {
        ForEachTemporalBackend([](SdlGpuRendererBackend& backend) { GpuTemporal::ExpectASlantedEdgeToGetIntermediateLevels(backend); });
    }

    TEST(SdlGpuTemporalPixelTest, AThinBarHoldsUnderASlowPan) {
        ForEachTemporalBackend([](SdlGpuRendererBackend& backend) { GpuTemporal::ExpectAThinBarToHoldUnderASlowPan(backend); });
    }

    TEST(SdlGpuTemporalPixelTest, AFastBarLeavesNoTrail) {
        ForEachTemporalBackend([](SdlGpuRendererBackend& backend) { GpuTemporal::ExpectAFastBarToLeaveNoTrail(backend); });
    }

    TEST(SdlGpuTemporalPixelTest, UncoveredBackgroundIsFresh) {
        ForEachTemporalBackend([](SdlGpuRendererBackend& backend) { GpuTemporal::ExpectUncoveredBackgroundToBeFresh(backend); });
    }

    TEST(SdlGpuTemporalPixelTest, AColorChangeIsFollowed) {
        ForEachTemporalBackend([](SdlGpuRendererBackend& backend) { GpuTemporal::ExpectAColorChangeToBeFollowed(backend); });
    }

    TEST(SdlGpuTemporalPixelTest, MomentsAreRepeatable) {
        ForEachTemporalBackend([](SdlGpuRendererBackend& backend) { GpuTemporal::ExpectMomentsToBeRepeatable(backend); });
    }

}  // namespace BECore::Tests
