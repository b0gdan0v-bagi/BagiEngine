#include <Common/GpuScaleCases.h>
#include <SdlGpu/SdlGpuTestSupport.h>

namespace BECore::Tests {

    namespace {

        void ForEachScaleBackend(FunctionRef<void(SdlGpuRendererBackend&)> body) {
            ForEachSdlGpuBackend(GpuHdr::kWidth, GpuHdr::kHeight, [&body](SdlGpuRendererBackend& backend, SdlGpuDriver) { body(backend); });
        }

    }  // namespace

    TEST(SdlGpuScalePixelTest, AScaledPictureStandsWhereTheWholeOneDoes) {
        ForEachScaleBackend([](SdlGpuRendererBackend& backend) { GpuScale::ExpectAScaledPictureWhereTheWholeOneIs(backend); });
    }

    TEST(SdlGpuScalePixelTest, TheScaledPostChainStandsWhereTheWholeOneDoes) {
        ForEachScaleBackend([](SdlGpuRendererBackend& backend) { GpuScale::ExpectAScaledPostChainWhereTheWholeOneIs(backend); });
    }

    TEST(SdlGpuScalePixelTest, TheTwoDStaysSharpOverAScaledPicture) {
        ForEachScaleBackend([](SdlGpuRendererBackend& backend) { GpuScale::ExpectTheTwoDToStaySharpOverAScaledPicture(backend); });
    }

    TEST(SdlGpuScalePixelTest, AScaledPictureFillsABoundTarget) {
        ForEachScaleBackend([](SdlGpuRendererBackend& backend) { GpuScale::ExpectAScaledPictureInABoundTarget(backend); });
    }

}  // namespace BECore::Tests
