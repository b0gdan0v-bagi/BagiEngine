#include <Common/GpuLodFadeCases.h>
#include <WebGl/WebGlTestSupport.h>

// The fade of instance sets and instances on the WebGL backend: the pictures of the other GPU backends

namespace BECore::Tests {

    TEST(WebGlLodFadePixelTest, TwoSetsOfOneBorderShareThePixelsOfACopy) {
        WithWebGlBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](WebGlRendererBackend& backend) { GpuLodFade::ExpectTwoSetsOfOneBorderToShareThePixelsOfACopy(backend); });
    }

    TEST(WebGlLodFadePixelTest, TheDrawDistanceThinsACopyOutAndThenDropsIt) {
        WithWebGlBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](WebGlRendererBackend& backend) { GpuLodFade::ExpectTheDrawDistanceToThinACopyOut(backend); });
    }

    TEST(WebGlLodFadePixelTest, AFadingSetCastsWhereItsCopiesAreDrawn) {
        WithWebGlBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](WebGlRendererBackend& backend) { GpuLodFade::ExpectAFadingSetToCastWhereItsCopiesAreDrawn(backend); });
    }

    TEST(WebGlLodFadePixelTest, APairOfInstancesCoversAStaticShapeOnce) {
        WithWebGlBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](WebGlRendererBackend& backend) { GpuLodFade::ExpectAPairOfInstancesToCoverAStaticShapeOnce(backend); });
    }

    TEST(WebGlLodFadePixelTest, APairOfInstancesCoversASkinnedShapeOnce) {
        WithWebGlBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](WebGlRendererBackend& backend) { GpuLodFade::ExpectAPairOfInstancesToCoverASkinnedShapeOnce(backend); });
    }

    TEST(WebGlLodFadePixelTest, AFlatPictureShowsWhatTheMeshShows) {
        WithWebGlBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](WebGlRendererBackend& backend) { GpuLodFade::ExpectAFlatPictureToShowWhatTheMeshShows(backend); });
    }

}  // namespace BECore::Tests
