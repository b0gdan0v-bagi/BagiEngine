#include <Common/GpuLodFadeCases.h>
#include <WebGpu/WebGpuTestSupport.h>

// The fade of instance sets and instances on the WebGPU backend: the pictures of the other GPU backends

namespace BECore::Tests {

    TEST(WebGpuLodFadePixelTest, TwoSetsOfOneBorderShareThePixelsOfACopy) {
        WithWebGpuBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](WebGpuRendererBackend& backend) { GpuLodFade::ExpectTwoSetsOfOneBorderToShareThePixelsOfACopy(backend); });
    }

    TEST(WebGpuLodFadePixelTest, TheDrawDistanceThinsACopyOutAndThenDropsIt) {
        WithWebGpuBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](WebGpuRendererBackend& backend) { GpuLodFade::ExpectTheDrawDistanceToThinACopyOut(backend); });
    }

    TEST(WebGpuLodFadePixelTest, AFadingSetCastsWhereItsCopiesAreDrawn) {
        WithWebGpuBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](WebGpuRendererBackend& backend) { GpuLodFade::ExpectAFadingSetToCastWhereItsCopiesAreDrawn(backend); });
    }

    TEST(WebGpuLodFadePixelTest, APairOfInstancesCoversAStaticShapeOnce) {
        WithWebGpuBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](WebGpuRendererBackend& backend) { GpuLodFade::ExpectAPairOfInstancesToCoverAStaticShapeOnce(backend); });
    }

    TEST(WebGpuLodFadePixelTest, APairOfInstancesCoversASkinnedShapeOnce) {
        WithWebGpuBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](WebGpuRendererBackend& backend) { GpuLodFade::ExpectAPairOfInstancesToCoverASkinnedShapeOnce(backend); });
    }

    TEST(WebGpuLodFadePixelTest, AFlatPictureShowsWhatTheMeshShows) {
        WithWebGpuBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](WebGpuRendererBackend& backend) { GpuLodFade::ExpectAFlatPictureToShowWhatTheMeshShows(backend); });
    }

}  // namespace BECore::Tests
