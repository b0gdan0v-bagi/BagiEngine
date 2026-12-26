#include <Common/GpuMotionCases.h>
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

    TEST(VulkanGpuTemporalPixelTest, ASkinnedBendMovesEachHeightByItsShare) {
        ForEachTemporalBackend([](VulkanRendererBackend& backend) { GpuMotion::ExpectASkinnedBendToMoveEachHeightByItsShare(backend); });
    }

    TEST(VulkanGpuTemporalPixelTest, ASwayingSetHasTheWindsMotion) {
        ForEachTemporalBackend([](VulkanRendererBackend& backend) { GpuMotion::ExpectASwayingSetToHaveTheWindsMotion(backend); });
    }

    TEST(VulkanGpuTemporalPixelTest, ParticlesAndSeeThroughMeshesAreReactive) {
        ForEachTemporalBackend([](VulkanRendererBackend& backend) { GpuMotion::ExpectParticlesAndSeeThroughMeshesToBeReactive(backend); });
    }

}  // namespace BECore::Tests
