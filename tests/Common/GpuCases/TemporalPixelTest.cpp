#include <Common/GpuCases/GpuTestBackend.h>
#include <Common/GpuMotionCases.h>
#include <Common/GpuTemporalCases.h>

// The cases need no shader of their own: a page has the shaders of the motion vectors cooked by the desktop build

namespace BECore::Tests {

    namespace {

        void ForEachTemporalBackend(FunctionRef<void(IRenderer&)> body) {
            GpuBackend::ForEach(GpuMotion::kWidth, GpuMotion::kHeight, body);
        }

    }  // namespace

    TEST(BE_GPU_SUITE(TemporalPixelTest), TheCameraMovesEverySurfaceByItsDistance) {
        ForEachTemporalBackend([](IRenderer& backend) { GpuMotion::ExpectTheCameraToMoveEverySurfaceByItsDistance(backend); });
    }

    TEST(BE_GPU_SUITE(TemporalPixelTest), AMovedBarHasItsOwnMotion) {
        ForEachTemporalBackend([](IRenderer& backend) { GpuMotion::ExpectAMovedBarToHaveItsOwnMotion(backend); });
    }

    TEST(BE_GPU_SUITE(TemporalPixelTest), AHiddenMeshWritesNoMotion) {
        ForEachTemporalBackend([](IRenderer& backend) { GpuMotion::ExpectAHiddenMeshToWriteNoMotion(backend); });
    }

    TEST(BE_GPU_SUITE(TemporalPixelTest), AFrontCulledMeshWritesTheMotionOfTheFaceItShows) {
        ForEachTemporalBackend([](IRenderer& backend) { GpuMotion::ExpectAFrontCulledMeshToWriteTheMotionOfTheFaceItShows(backend); });
    }

    TEST(BE_GPU_SUITE(TemporalPixelTest), ASkinnedBendMovesEachHeightByItsShare) {
        ForEachTemporalBackend([](IRenderer& backend) { GpuMotion::ExpectASkinnedBendToMoveEachHeightByItsShare(backend); });
    }

    TEST(BE_GPU_SUITE(TemporalPixelTest), ASwayingSetHasTheWindsMotion) {
        ForEachTemporalBackend([](IRenderer& backend) { GpuMotion::ExpectASwayingSetToHaveTheWindsMotion(backend); });
    }

    TEST(BE_GPU_SUITE(TemporalPixelTest), ParticlesAndSeeThroughMeshesAreReactive) {
        ForEachTemporalBackend([](IRenderer& backend) { GpuMotion::ExpectParticlesAndSeeThroughMeshesToBeReactive(backend); });
    }

    TEST(BE_GPU_SUITE(TemporalPixelTest), ASlantedEdgeGetsIntermediateLevels) {
        ForEachTemporalBackend([](IRenderer& backend) { GpuTemporal::ExpectASlantedEdgeToGetIntermediateLevels(backend); });
    }

    TEST(BE_GPU_SUITE(TemporalPixelTest), AThinBarHoldsUnderASlowPan) {
        ForEachTemporalBackend([](IRenderer& backend) { GpuTemporal::ExpectAThinBarToHoldUnderASlowPan(backend); });
    }

    TEST(BE_GPU_SUITE(TemporalPixelTest), AFastBarLeavesNoTrail) {
        ForEachTemporalBackend([](IRenderer& backend) { GpuTemporal::ExpectAFastBarToLeaveNoTrail(backend); });
    }

    TEST(BE_GPU_SUITE(TemporalPixelTest), UncoveredBackgroundIsFresh) {
        ForEachTemporalBackend([](IRenderer& backend) { GpuTemporal::ExpectUncoveredBackgroundToBeFresh(backend); });
    }

    TEST(BE_GPU_SUITE(TemporalPixelTest), AColorChangeIsFollowed) {
        ForEachTemporalBackend([](IRenderer& backend) { GpuTemporal::ExpectAColorChangeToBeFollowed(backend); });
    }

    TEST(BE_GPU_SUITE(TemporalPixelTest), MomentsAreRepeatable) {
        ForEachTemporalBackend([](IRenderer& backend) { GpuTemporal::ExpectMomentsToBeRepeatable(backend); });
    }

}  // namespace BECore::Tests
