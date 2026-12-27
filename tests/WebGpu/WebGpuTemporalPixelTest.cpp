#include <Common/GpuMotionCases.h>
#include <Common/GpuTemporalCases.h>
#include <WebGpu/WebGpuTestSupport.h>

// The cases need no shader of their own: the shaders of the motion vectors come cooked from the desktop build, as for GpuHdr's tonemap cases

namespace BECore::Tests {

    namespace {

        void WithTemporalBackend(FunctionRef<void(WebGpuRendererBackend& backend)> body) {
            WithWebGpuBackend(GpuMotion::kWidth, GpuMotion::kHeight, body);
        }

    }  // namespace

    TEST(WebGpuTemporalPixelTest, TheCameraMovesEverySurfaceByItsDistance) {
        WithTemporalBackend([](WebGpuRendererBackend& backend) { GpuMotion::ExpectTheCameraToMoveEverySurfaceByItsDistance(backend); });
    }

    TEST(WebGpuTemporalPixelTest, AMovedBarHasItsOwnMotion) {
        WithTemporalBackend([](WebGpuRendererBackend& backend) { GpuMotion::ExpectAMovedBarToHaveItsOwnMotion(backend); });
    }

    TEST(WebGpuTemporalPixelTest, AHiddenMeshWritesNoMotion) {
        WithTemporalBackend([](WebGpuRendererBackend& backend) { GpuMotion::ExpectAHiddenMeshToWriteNoMotion(backend); });
    }

    TEST(WebGpuTemporalPixelTest, AFrontCulledMeshWritesTheMotionOfTheFaceItShows) {
        WithTemporalBackend([](WebGpuRendererBackend& backend) { GpuMotion::ExpectAFrontCulledMeshToWriteTheMotionOfTheFaceItShows(backend); });
    }

    TEST(WebGpuTemporalPixelTest, ASkinnedBendMovesEachHeightByItsShare) {
        WithTemporalBackend([](WebGpuRendererBackend& backend) { GpuMotion::ExpectASkinnedBendToMoveEachHeightByItsShare(backend); });
    }

    TEST(WebGpuTemporalPixelTest, ASwayingSetHasTheWindsMotion) {
        WithTemporalBackend([](WebGpuRendererBackend& backend) { GpuMotion::ExpectASwayingSetToHaveTheWindsMotion(backend); });
    }

    TEST(WebGpuTemporalPixelTest, ParticlesAndSeeThroughMeshesAreReactive) {
        WithTemporalBackend([](WebGpuRendererBackend& backend) { GpuMotion::ExpectParticlesAndSeeThroughMeshesToBeReactive(backend); });
    }

    TEST(WebGpuTemporalPixelTest, ASlantedEdgeGetsIntermediateLevels) {
        WithTemporalBackend([](WebGpuRendererBackend& backend) { GpuTemporal::ExpectASlantedEdgeToGetIntermediateLevels(backend); });
    }

    TEST(WebGpuTemporalPixelTest, AThinBarHoldsUnderASlowPan) {
        WithTemporalBackend([](WebGpuRendererBackend& backend) { GpuTemporal::ExpectAThinBarToHoldUnderASlowPan(backend); });
    }

    TEST(WebGpuTemporalPixelTest, AFastBarLeavesNoTrail) {
        WithTemporalBackend([](WebGpuRendererBackend& backend) { GpuTemporal::ExpectAFastBarToLeaveNoTrail(backend); });
    }

    TEST(WebGpuTemporalPixelTest, UncoveredBackgroundIsFresh) {
        WithTemporalBackend([](WebGpuRendererBackend& backend) { GpuTemporal::ExpectUncoveredBackgroundToBeFresh(backend); });
    }

    TEST(WebGpuTemporalPixelTest, AColorChangeIsFollowed) {
        WithTemporalBackend([](WebGpuRendererBackend& backend) { GpuTemporal::ExpectAColorChangeToBeFollowed(backend); });
    }

    TEST(WebGpuTemporalPixelTest, MomentsAreRepeatable) {
        WithTemporalBackend([](WebGpuRendererBackend& backend) { GpuTemporal::ExpectMomentsToBeRepeatable(backend); });
    }

}  // namespace BECore::Tests
