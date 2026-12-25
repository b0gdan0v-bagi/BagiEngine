#include <Common/GpuScreenTextureCases.h>
#include <Vulkan/VulkanTestSupport.h>

namespace BECore::Tests {

    TEST(VulkanGpuScreenTextureTest, ShowsBesideSevenNumberedSlots) {
        ForEachOffscreenBackend(GpuPass::kWidth, GpuPass::kHeight, [](VulkanRendererBackend& backend) { GpuScreenTexture::ExpectTheScreenTextureToDrawBesideSevenNumbered(backend); });
    }

    TEST(VulkanGpuScreenTextureTest, ShowsAResizedTargetFromFrameToFrame) {
        ForEachOffscreenBackend(GpuPass::kWidth, GpuPass::kHeight, [](VulkanRendererBackend& backend) { GpuScreenTexture::ExpectAResizedScreenTargetToShow(backend); });
    }

    TEST(VulkanGpuScreenTextureTest, ReadsADepthTexture) {
        ForEachOffscreenBackend(GpuPass::kWidth, GpuPass::kHeight, [](VulkanRendererBackend& backend) { GpuScreenTexture::ExpectADepthTextureInTheScreenSlotToBeRead(backend); });
    }

    TEST(VulkanGpuScreenTextureTest, DrawsBesideFrameStorageAndAlone) {
        ForEachOffscreenBackend(GpuPass::kWidth, GpuPass::kHeight, [](VulkanRendererBackend& backend) { GpuScreenTexture::ExpectTheScreenTextureBesideStorageAndAlone(backend); });
    }

}  // namespace BECore::Tests
