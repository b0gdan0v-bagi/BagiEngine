#include <Common/GpuScaleCases.h>
#include <WebGpu/WebGpuTestSupport.h>

// The scaled 3D picture on the WebGPU backend. The cases need no shader of their own: the upscale, FXAA and the tonemap come cooked from the
// desktop build, as for GpuHdr's tonemap cases

namespace BECore::Tests {

    namespace {

        void WithScaleBackend(FunctionRef<void(WebGpuRendererBackend& backend)> body) {
            WithWebGpuBackend(GpuHdr::kWidth, GpuHdr::kHeight, body);
        }

    }  // namespace

    TEST(WebGpuScalePixelTest, AScaledPictureStandsWhereTheWholeOneDoes) {
        WithScaleBackend([](WebGpuRendererBackend& backend) { GpuScale::ExpectAScaledPictureWhereTheWholeOneIs(backend); });
    }

    TEST(WebGpuScalePixelTest, TheScaledPostChainStandsWhereTheWholeOneDoes) {
        WithScaleBackend([](WebGpuRendererBackend& backend) { GpuScale::ExpectAScaledPostChainWhereTheWholeOneIs(backend); });
    }

    TEST(WebGpuScalePixelTest, TheTwoDStaysSharpOverAScaledPicture) {
        WithScaleBackend([](WebGpuRendererBackend& backend) { GpuScale::ExpectTheTwoDToStaySharpOverAScaledPicture(backend); });
    }

    TEST(WebGpuScalePixelTest, AScaledPictureFillsABoundTarget) {
        WithScaleBackend([](WebGpuRendererBackend& backend) { GpuScale::ExpectAScaledPictureInABoundTarget(backend); });
    }

}  // namespace BECore::Tests
