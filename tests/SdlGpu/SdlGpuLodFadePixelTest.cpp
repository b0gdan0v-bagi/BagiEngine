#include <Common/GpuLodFadeCases.h>
#include <SdlGpu/SdlGpuTestSupport.h>

namespace BECore::Tests {

    namespace {

        void ForEachLodFadeBackend(uint32_t width, uint32_t height, FunctionRef<void(SdlGpuRendererBackend&)> body) {
            ForEachSdlGpuBackend(width, height, [&body](SdlGpuRendererBackend& backend, SdlGpuDriver) { body(backend); });
        }

    }  // namespace

    TEST(SdlGpuLodFadePixelTest, TwoSetsOfOneBorderShareThePixelsOfACopy) {
        ForEachLodFadeBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](SdlGpuRendererBackend& backend) { GpuLodFade::ExpectTwoSetsOfOneBorderToShareThePixelsOfACopy(backend); });
    }

    TEST(SdlGpuLodFadePixelTest, TheDrawDistanceThinsACopyOutAndThenDropsIt) {
        ForEachLodFadeBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](SdlGpuRendererBackend& backend) { GpuLodFade::ExpectTheDrawDistanceToThinACopyOut(backend); });
    }

    TEST(SdlGpuLodFadePixelTest, AFadingSetCastsWhereItsCopiesAreDrawn) {
        ForEachLodFadeBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](SdlGpuRendererBackend& backend) { GpuLodFade::ExpectAFadingSetToCastWhereItsCopiesAreDrawn(backend); });
    }

    TEST(SdlGpuLodFadePixelTest, APairOfInstancesCoversAStaticShapeOnce) {
        ForEachLodFadeBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](SdlGpuRendererBackend& backend) { GpuLodFade::ExpectAPairOfInstancesToCoverAStaticShapeOnce(backend); });
    }

    TEST(SdlGpuLodFadePixelTest, APairOfInstancesCoversASkinnedShapeOnce) {
        ForEachLodFadeBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](SdlGpuRendererBackend& backend) { GpuLodFade::ExpectAPairOfInstancesToCoverASkinnedShapeOnce(backend); });
    }

    TEST(SdlGpuLodFadePixelTest, AFlatPictureShowsWhatTheMeshShows) {
        ForEachLodFadeBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](SdlGpuRendererBackend& backend) { GpuLodFade::ExpectAFlatPictureToShowWhatTheMeshShows(backend); });
    }

}  // namespace BECore::Tests
