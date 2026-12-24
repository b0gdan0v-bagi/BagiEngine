#include <Common/GpuLodFadeCases.h>
#include <CoreVulkan/VulkanRendererBackend.h>
#include <Vulkan/VulkanTestSupport.h>

namespace BECore::Tests {

    TEST(VulkanGpuLodFadePixelTest, TwoSetsOfOneBorderShareThePixelsOfACopy) {
        ForEachOffscreenBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](VulkanRendererBackend& backend) { GpuLodFade::ExpectTwoSetsOfOneBorderToShareThePixelsOfACopy(backend); });
    }

    TEST(VulkanGpuLodFadePixelTest, TheDrawDistanceThinsACopyOutAndThenDropsIt) {
        ForEachOffscreenBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](VulkanRendererBackend& backend) { GpuLodFade::ExpectTheDrawDistanceToThinACopyOut(backend); });
    }

    TEST(VulkanGpuLodFadePixelTest, AFadingSetCastsWhereItsCopiesAreDrawn) {
        ForEachOffscreenBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](VulkanRendererBackend& backend) { GpuLodFade::ExpectAFadingSetToCastWhereItsCopiesAreDrawn(backend); });
    }

    TEST(VulkanGpuLodFadePixelTest, APairOfInstancesCoversAStaticShapeOnce) {
        ForEachOffscreenBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](VulkanRendererBackend& backend) { GpuLodFade::ExpectAPairOfInstancesToCoverAStaticShapeOnce(backend); });
    }

    TEST(VulkanGpuLodFadePixelTest, APairOfInstancesCoversASkinnedShapeOnce) {
        ForEachOffscreenBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](VulkanRendererBackend& backend) { GpuLodFade::ExpectAPairOfInstancesToCoverASkinnedShapeOnce(backend); });
    }

    TEST(VulkanGpuLodFadePixelTest, AFlatPictureShowsWhatTheMeshShows) {
        ForEachOffscreenBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](VulkanRendererBackend& backend) { GpuLodFade::ExpectAFlatPictureToShowWhatTheMeshShows(backend); });
    }

}  // namespace BECore::Tests
