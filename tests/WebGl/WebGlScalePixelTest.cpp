#include <Common/GpuScaleCases.h>
#include <WebGl/WebGlTestSupport.h>

// The scaled 3D picture on the WebGL backend. The cases need no shader of their own: the upscale, FXAA and the tonemap come cooked from the
// desktop build, as for GpuHdr's tonemap cases

namespace BECore::Tests {

    namespace {

        void WithScaleBackend(FunctionRef<void(WebGlRendererBackend& backend)> body) {
            WithWebGlBackend(GpuHdr::kWidth, GpuHdr::kHeight, body);
        }

    }  // namespace

    TEST(WebGlScalePixelTest, AScaledPictureStandsWhereTheWholeOneDoes) {
        WithScaleBackend([](WebGlRendererBackend& backend) { GpuScale::ExpectAScaledPictureWhereTheWholeOneIs(backend); });
    }

    TEST(WebGlScalePixelTest, TheScaledPostChainStandsWhereTheWholeOneDoes) {
        WithScaleBackend([](WebGlRendererBackend& backend) { GpuScale::ExpectAScaledPostChainWhereTheWholeOneIs(backend); });
    }

    TEST(WebGlScalePixelTest, TheTwoDStaysSharpOverAScaledPicture) {
        WithScaleBackend([](WebGlRendererBackend& backend) { GpuScale::ExpectTheTwoDToStaySharpOverAScaledPicture(backend); });
    }

    TEST(WebGlScalePixelTest, AScaledPictureFillsABoundTarget) {
        WithScaleBackend([](WebGlRendererBackend& backend) { GpuScale::ExpectAScaledPictureInABoundTarget(backend); });
    }

}  // namespace BECore::Tests
