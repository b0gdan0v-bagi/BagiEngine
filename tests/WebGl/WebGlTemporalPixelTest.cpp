#include <Common/GpuMotionCases.h>
#include <Common/GpuTemporalCases.h>
#include <WebGl/WebGlTestSupport.h>

// The cases need no shader of their own: the shaders of the motion vectors come cooked from the desktop build, as for GpuHdr's tonemap cases

namespace BECore::Tests {

    namespace {

        void WithTemporalBackend(FunctionRef<void(WebGlRendererBackend& backend)> body) {
            WithWebGlBackend(GpuMotion::kWidth, GpuMotion::kHeight, body);
        }

    }  // namespace

    TEST(WebGlTemporalPixelTest, TheCameraMovesEverySurfaceByItsDistance) {
        WithTemporalBackend([](WebGlRendererBackend& backend) { GpuMotion::ExpectTheCameraToMoveEverySurfaceByItsDistance(backend); });
    }

    TEST(WebGlTemporalPixelTest, AMovedBarHasItsOwnMotion) {
        WithTemporalBackend([](WebGlRendererBackend& backend) { GpuMotion::ExpectAMovedBarToHaveItsOwnMotion(backend); });
    }

    TEST(WebGlTemporalPixelTest, AHiddenMeshWritesNoMotion) {
        WithTemporalBackend([](WebGlRendererBackend& backend) { GpuMotion::ExpectAHiddenMeshToWriteNoMotion(backend); });
    }

    TEST(WebGlTemporalPixelTest, AFrontCulledMeshWritesTheMotionOfTheFaceItShows) {
        WithTemporalBackend([](WebGlRendererBackend& backend) { GpuMotion::ExpectAFrontCulledMeshToWriteTheMotionOfTheFaceItShows(backend); });
    }

    TEST(WebGlTemporalPixelTest, ASkinnedBendMovesEachHeightByItsShare) {
        WithTemporalBackend([](WebGlRendererBackend& backend) { GpuMotion::ExpectASkinnedBendToMoveEachHeightByItsShare(backend); });
    }

    TEST(WebGlTemporalPixelTest, ASwayingSetHasTheWindsMotion) {
        WithTemporalBackend([](WebGlRendererBackend& backend) { GpuMotion::ExpectASwayingSetToHaveTheWindsMotion(backend); });
    }

    TEST(WebGlTemporalPixelTest, ParticlesAndSeeThroughMeshesAreReactive) {
        WithTemporalBackend([](WebGlRendererBackend& backend) { GpuMotion::ExpectParticlesAndSeeThroughMeshesToBeReactive(backend); });
    }

    TEST(WebGlTemporalPixelTest, ASlantedEdgeGetsIntermediateLevels) {
        WithTemporalBackend([](WebGlRendererBackend& backend) { GpuTemporal::ExpectASlantedEdgeToGetIntermediateLevels(backend); });
    }

    TEST(WebGlTemporalPixelTest, AThinBarHoldsUnderASlowPan) {
        WithTemporalBackend([](WebGlRendererBackend& backend) { GpuTemporal::ExpectAThinBarToHoldUnderASlowPan(backend); });
    }

    TEST(WebGlTemporalPixelTest, AFastBarLeavesNoTrail) {
        WithTemporalBackend([](WebGlRendererBackend& backend) { GpuTemporal::ExpectAFastBarToLeaveNoTrail(backend); });
    }

    TEST(WebGlTemporalPixelTest, UncoveredBackgroundIsFresh) {
        WithTemporalBackend([](WebGlRendererBackend& backend) { GpuTemporal::ExpectUncoveredBackgroundToBeFresh(backend); });
    }

    TEST(WebGlTemporalPixelTest, AColorChangeIsFollowed) {
        WithTemporalBackend([](WebGlRendererBackend& backend) { GpuTemporal::ExpectAColorChangeToBeFollowed(backend); });
    }

    TEST(WebGlTemporalPixelTest, MomentsAreRepeatable) {
        WithTemporalBackend([](WebGlRendererBackend& backend) { GpuTemporal::ExpectMomentsToBeRepeatable(backend); });
    }

}  // namespace BECore::Tests
