#include <Common/GpuSamplingCases.h>
#include <Vulkan/VulkanTestSupport.h>

namespace BECore::Tests {

    namespace {

        void ForEachSamplingBackend(FunctionRef<void(VulkanRendererBackend&)> body) {
            ForEachOffscreenBackend(GpuSampling::kWidth, GpuSampling::kHeight, body);
        }

    }  // namespace

    TEST(VulkanGpuSamplingPixelTest, EachWrapModeShowsItsTexelsPastTheEdges) {
        ForEachSamplingBackend([](VulkanRendererBackend& backend) { GpuSampling::ExpectEachWrapModeToShowItsTexelsPastTheEdges(backend); });
    }

    TEST(VulkanGpuSamplingPixelTest, ASamplingEndsWithItsBinding) {
        ForEachSamplingBackend([](VulkanRendererBackend& backend) { GpuSampling::ExpectASamplingToEndWithItsBinding(backend); });
    }

    TEST(VulkanGpuSamplingPixelTest, ATargetTextureClampsInASlotThatRepeated) {
        ForEachSamplingBackend([](VulkanRendererBackend& backend) { GpuSampling::ExpectATargetTextureToClampInASlotThatRepeated(backend); });
    }

    TEST(VulkanGpuSamplingPixelTest, AnisotropyKeepsTheStripesOfASqueezedQuad) {
        ForEachSamplingBackend([](VulkanRendererBackend& backend) { GpuSampling::ExpectAnisotropyToKeepTheStripesOfASqueezedQuad(backend); });
    }

}  // namespace BECore::Tests
