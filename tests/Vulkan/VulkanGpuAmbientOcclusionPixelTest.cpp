#include <Common/GpuAmbientOcclusionCases.h>
#include <CoreVulkan/VulkanRendererBackend.h>
#include <Vulkan/VulkanTestSupport.h>

namespace BECore::Tests {

    namespace {

        void ForEachOcclusionBackend(FunctionRef<void(VulkanRendererBackend&)> body) {
            ForEachOffscreenBackend(GpuAmbientOcclusion::kWidth, GpuAmbientOcclusion::kHeight, body);
        }

    }  // namespace

    TEST(VulkanGpuAmbientOcclusionPixelTest, AContactDarkensTheFloorAtTheFootOfABox) {
        ForEachOcclusionBackend([](VulkanRendererBackend& backend) { GpuAmbientOcclusion::ExpectAContactToDarkenTheFloorAtTheFootOfABox(backend); });
    }

    TEST(VulkanGpuAmbientOcclusionPixelTest, AnOpenPlaneKeepsItsBytes) {
        ForEachOcclusionBackend([](VulkanRendererBackend& backend) { GpuAmbientOcclusion::ExpectAnOpenPlaneToKeepItsBytes(backend); });
    }

    TEST(VulkanGpuAmbientOcclusionPixelTest, ANearObjectLeavesNoHaloBehindIt) {
        ForEachOcclusionBackend([](VulkanRendererBackend& backend) { GpuAmbientOcclusion::ExpectNoHaloBehindANearObject(backend); });
    }

    TEST(VulkanGpuAmbientOcclusionPixelTest, TheSunStaysUndimmed) {
        ForEachOcclusionBackend([](VulkanRendererBackend& backend) { GpuAmbientOcclusion::ExpectTheSunToStayUndimmed(backend); });
    }

    TEST(VulkanGpuAmbientOcclusionPixelTest, TheRadiusAndTheStrengthScaleTheOcclusion) {
        ForEachOcclusionBackend([](VulkanRendererBackend& backend) { GpuAmbientOcclusion::ExpectTheRadiusAndTheStrengthToScaleTheOcclusion(backend); });
    }

    TEST(VulkanGpuAmbientOcclusionPixelTest, TheBlurDoesNotBleedAcrossASilhouette) {
        ForEachOcclusionBackend([](VulkanRendererBackend& backend) { GpuAmbientOcclusion::ExpectTheBlurNotToBleedAcrossASilhouette(backend); });
    }

    TEST(VulkanGpuAmbientOcclusionPixelTest, ASurfaceUnderAnEnvironmentAndAShadowIsOccluded) {
        ForEachOcclusionBackend([](VulkanRendererBackend& backend) { GpuAmbientOcclusion::ExpectASurfaceUnderAnEnvironmentAndAShadowToBeOccluded(backend); });
    }

    TEST(VulkanGpuAmbientOcclusionPixelTest, DiscardedPixelsOccludeNothing) {
        ForEachOcclusionBackend([](VulkanRendererBackend& backend) { GpuAmbientOcclusion::ExpectDiscardedPixelsToOccludeNothing(backend); });
    }

    TEST(VulkanGpuAmbientOcclusionPixelTest, ATranslucentMeshNeitherOccludesNorIsOccluded) {
        ForEachOcclusionBackend([](VulkanRendererBackend& backend) { GpuAmbientOcclusion::ExpectATranslucentMeshNeitherToOccludeNorToBeOccluded(backend); });
    }

    TEST(VulkanGpuAmbientOcclusionPixelTest, ATargetOfAnotherSizeIsOccluded) {
        ForEachOcclusionBackend([](VulkanRendererBackend& backend) { GpuAmbientOcclusion::ExpectATargetOfAnotherSizeToBeOccluded(backend); });
    }

    TEST(VulkanGpuAmbientOcclusionPixelTest, AnOcclusionTurnedOffLeavesNoTrace) {
        ForEachOcclusionBackend([](VulkanRendererBackend& backend) { GpuAmbientOcclusion::ExpectNoTraceOfAnOcclusionTurnedOff(backend); });
    }

}  // namespace BECore::Tests
