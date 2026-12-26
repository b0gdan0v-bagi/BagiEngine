#include <Common/GpuInstancingCases.h>
#include <CoreVulkan/Gpu/VulkanGpuDevice.h>
#include <CoreVulkan/VulkanRendererBackend.h>
#include <Vulkan/VulkanTestSupport.h>

namespace BECore::Tests {

    TEST(VulkanGpuInstancingTest, InstancedDrawsCountOneSubmissionAndKeepTheirBlocks) {
        ForEachOffscreenBackend(GpuPass::kWidth, GpuPass::kHeight, [](VulkanRendererBackend& backend) {
            GpuPass::ExpectInstancedDrawsToCountOneSubmissionAndKeepTheirBlocks(backend, VulkanRendererBackend::kMaxFramesInFlight,
                                                                                [&backend] { return static_cast<VulkanGpuDevice&>(*backend.GetGpuDevice()).GetFrameGeometryCapacity(); });
        });
    }

    TEST(VulkanGpuInstancingTest, InstancesHaveTheirOwnPlaceTintAndPartOfTheAtlas) {
        ForEachOffscreenBackend(GpuPass::kWidth, GpuPass::kHeight,
                                [](VulkanRendererBackend& backend) { GpuPass::ExpectInstancesToHaveTheirOwnPlaceTintAndPartOfTheAtlas(backend, VulkanRendererBackend::kMaxFramesInFlight); });
    }

    TEST(VulkanGpuInstancingTest, AnInstanceBufferDrawsFromAnyFirstInstanceInAnyFrame) {
        ForEachOffscreenBackend(GpuPass::kWidth, GpuPass::kHeight,
                                [](VulkanRendererBackend& backend) { GpuPass::ExpectAnInstanceBufferToDrawFromAnyFirstInstanceInAnyFrame(backend, VulkanRendererBackend::kMaxFramesInFlight); });
    }

    TEST(VulkanGpuInstancingTest, AnInstancedDepthPassShadowsWhatTheSameBlockDraws) {
        ForEachOffscreenBackend(GpuPass::kWidth, GpuPass::kHeight,
                                [](VulkanRendererBackend& backend) { GpuPass::ExpectAnInstancedDepthPassToShadowWhatTheSameBlockDraws(backend, VulkanRendererBackend::kMaxFramesInFlight); });
    }

}  // namespace BECore::Tests
