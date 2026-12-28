#include <Common/GpuCases/GpuTestBackend.h>
#include <Common/GpuLodFadeCases.h>

namespace BECore::Tests {

    namespace {

        void ForEachLodFadeBackend(uint32_t width, uint32_t height, FunctionRef<void(IRenderer&)> body) {
            GpuBackend::ForEach(width, height, body);
        }

    }  // namespace

    TEST(BE_GPU_SUITE(LodFadePixelTest), TwoSetsOfOneBorderShareThePixelsOfACopy) {
        ForEachLodFadeBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](IRenderer& backend) { GpuLodFade::ExpectTwoSetsOfOneBorderToShareThePixelsOfACopy(backend); });
    }

    TEST(BE_GPU_SUITE(LodFadePixelTest), TheDrawDistanceThinsACopyOutAndThenDropsIt) {
        ForEachLodFadeBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](IRenderer& backend) { GpuLodFade::ExpectTheDrawDistanceToThinACopyOut(backend); });
    }

    TEST(BE_GPU_SUITE(LodFadePixelTest), AFadingSetCastsWhereItsCopiesAreDrawn) {
        ForEachLodFadeBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](IRenderer& backend) { GpuLodFade::ExpectAFadingSetToCastWhereItsCopiesAreDrawn(backend); });
    }

    TEST(BE_GPU_SUITE(LodFadePixelTest), APairOfInstancesCoversAStaticShapeOnce) {
        ForEachLodFadeBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](IRenderer& backend) { GpuLodFade::ExpectAPairOfInstancesToCoverAStaticShapeOnce(backend); });
    }

    TEST(BE_GPU_SUITE(LodFadePixelTest), APairOfInstancesCoversASkinnedShapeOnce) {
        ForEachLodFadeBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](IRenderer& backend) { GpuLodFade::ExpectAPairOfInstancesToCoverASkinnedShapeOnce(backend); });
    }

    TEST(BE_GPU_SUITE(LodFadePixelTest), AFlatPictureShowsWhatTheMeshShows) {
        ForEachLodFadeBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](IRenderer& backend) { GpuLodFade::ExpectAFlatPictureToShowWhatTheMeshShows(backend); });
    }

}  // namespace BECore::Tests
