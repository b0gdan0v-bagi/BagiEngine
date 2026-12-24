#include <Common/GpuDepthCases.h>
#include <CoreVulkan/VulkanRendererBackend.h>
#include <Vulkan/VulkanTestSupport.h>

namespace BECore::Tests {

    namespace {

        void ForEachDepthBackend(FunctionRef<void(VulkanRendererBackend&)> body) {
            ForEachOffscreenBackend(GpuHdr::kWidth, GpuHdr::kHeight, body);
        }

    }  // namespace

    TEST(VulkanGpuDepthPixelTest, TheDepthViewShowsTheDistances) {
        ForEachDepthBackend([](VulkanRendererBackend& backend) { GpuDepth::ExpectTheDepthViewToShowTheDistances(backend); });
    }

    TEST(VulkanGpuDepthPixelTest, TheNormalsViewShowsEachTilt) {
        ForEachDepthBackend([](VulkanRendererBackend& backend) { GpuDepth::ExpectTheNormalsViewToShowEachTilt(backend); });
    }

    TEST(VulkanGpuDepthPixelTest, SilhouettesKeepTheSurfaceNormal) {
        ForEachDepthBackend([](VulkanRendererBackend& backend) { GpuDepth::ExpectSilhouettesToKeepTheSurfaceNormal(backend); });
    }

    TEST(VulkanGpuDepthPixelTest, OnlyMeshPixelsWriteDepth) {
        ForEachDepthBackend([](VulkanRendererBackend& backend) { GpuDepth::ExpectOnlyMeshPixelsToWriteDepth(backend); });
    }

    TEST(VulkanGpuDepthPixelTest, AShadowedSceneShowsTheCameraDepth) {
        ForEachDepthBackend([](VulkanRendererBackend& backend) { GpuDepth::ExpectAShadowedSceneToShowTheCameraDepth(backend); });
    }

    TEST(VulkanGpuDepthPixelTest, ATargetOfAnotherSizeIsViewedAtItsOwn) {
        ForEachDepthBackend([](VulkanRendererBackend& backend) { GpuDepth::ExpectAViewOfATargetOfAnotherSize(backend); });
    }

    TEST(VulkanGpuDepthPixelTest, AViewTurnedOffLeavesNoTrace) {
        ForEachDepthBackend([](VulkanRendererBackend& backend) { GpuDepth::ExpectNoTraceOfAViewTurnedOff(backend); });
    }

}  // namespace BECore::Tests
