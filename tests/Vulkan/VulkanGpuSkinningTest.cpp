#include <Common/GpuSkinningCases.h>
#include <CoreVulkan/VulkanRendererBackend.h>
#include <Vulkan/VulkanTestSupport.h>

namespace BECore::Tests {

    TEST(VulkanGpuSkinningTest, SkinnedVerticesFollowTheirJoints) {
        ForEachOffscreenBackend(GpuPass::kWidth, GpuPass::kHeight, [](VulkanRendererBackend& backend) { GpuPass::ExpectSkinnedVerticesToFollowTheirJoints(backend); });
    }

    TEST(VulkanGpuSkinningTest, InstancesOfOneDrawTakeTheirOwnJoints) {
        ForEachOffscreenBackend(GpuPass::kWidth, GpuPass::kHeight, [](VulkanRendererBackend& backend) { GpuPass::ExpectInstancesOfOneDrawToTakeTheirOwnJoints(backend); });
    }

    TEST(VulkanGpuSkinningTest, EveryDrawReadsTheStorageBoundAtIt) {
        ForEachOffscreenBackend(GpuPass::kWidth, GpuPass::kHeight, [](VulkanRendererBackend& backend) { GpuPass::ExpectEveryDrawToReadTheStorageBoundAtIt(backend); });
    }

    TEST(VulkanGpuSkinningTest, ASkinnedMeshCastsAndReceivesTheShadowOfItsPose) {
        ForEachOffscreenBackend(GpuPass::kWidth, GpuPass::kHeight, [](VulkanRendererBackend& backend) { GpuPass::ExpectASkinnedMeshToCastAndReceiveTheShadowOfItsPose(backend); });
    }

    TEST(VulkanGpuSkinningTest, TheSampleModelIsDrawnInItsPose) {
        ForEachOffscreenBackend(GpuPass::kWidth, GpuPass::kHeight, [](VulkanRendererBackend& backend) { GpuPass::ExpectTheSampleModelToBeDrawnInItsPose(backend); });
    }

}  // namespace BECore::Tests
