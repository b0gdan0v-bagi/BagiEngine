#include <Common/GpuScreenTextureCases.h>
#include <SdlGpu/SdlGpuTestSupport.h>

namespace BECore::Tests {

    TEST(SdlGpuScreenTextureTest, ShowsBesideSevenNumberedSlots) {
        ForEachSdlGpuBackend(GpuPass::kWidth, GpuPass::kHeight, [](SdlGpuRendererBackend& backend, SdlGpuDriver) { GpuScreenTexture::ExpectTheScreenTextureToDrawBesideSevenNumbered(backend); });
    }

    TEST(SdlGpuScreenTextureTest, ShowsAResizedTargetFromFrameToFrame) {
        ForEachSdlGpuBackend(GpuPass::kWidth, GpuPass::kHeight, [](SdlGpuRendererBackend& backend, SdlGpuDriver) { GpuScreenTexture::ExpectAResizedScreenTargetToShow(backend); });
    }

    TEST(SdlGpuScreenTextureTest, ReadsADepthTexture) {
        ForEachSdlGpuBackend(GpuPass::kWidth, GpuPass::kHeight, [](SdlGpuRendererBackend& backend, SdlGpuDriver) { GpuScreenTexture::ExpectADepthTextureInTheScreenSlotToBeRead(backend); });
    }

    TEST(SdlGpuScreenTextureTest, DrawsBesideFrameStorageAndAlone) {
        ForEachSdlGpuBackend(GpuPass::kWidth, GpuPass::kHeight, [](SdlGpuRendererBackend& backend, SdlGpuDriver) { GpuScreenTexture::ExpectTheScreenTextureBesideStorageAndAlone(backend); });
    }

}  // namespace BECore::Tests
