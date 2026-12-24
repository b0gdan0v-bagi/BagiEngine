#include <Common/GpuDepthCases.h>
#include <WebGl/WebGlTestSupport.h>

// The depth of the lit pass on the WebGL backend. The cases need no shader of their own: the two views and the post chain come cooked from the
// desktop build, as for GpuHdr's tonemap cases

namespace BECore::Tests {

    namespace {

        void WithDepthBackend(FunctionRef<void(WebGlRendererBackend& backend)> body) {
            WithWebGlBackend(GpuHdr::kWidth, GpuHdr::kHeight, body);
        }

    }  // namespace

    TEST(WebGlDepthPixelTest, TheDepthViewShowsTheDistances) {
        WithDepthBackend([](WebGlRendererBackend& backend) { GpuDepth::ExpectTheDepthViewToShowTheDistances(backend); });
    }

    TEST(WebGlDepthPixelTest, TheNormalsViewShowsEachTilt) {
        WithDepthBackend([](WebGlRendererBackend& backend) { GpuDepth::ExpectTheNormalsViewToShowEachTilt(backend); });
    }

    TEST(WebGlDepthPixelTest, SilhouettesKeepTheSurfaceNormal) {
        WithDepthBackend([](WebGlRendererBackend& backend) { GpuDepth::ExpectSilhouettesToKeepTheSurfaceNormal(backend); });
    }

    TEST(WebGlDepthPixelTest, OnlyMeshPixelsWriteDepth) {
        WithDepthBackend([](WebGlRendererBackend& backend) { GpuDepth::ExpectOnlyMeshPixelsToWriteDepth(backend); });
    }

    TEST(WebGlDepthPixelTest, AShadowedSceneShowsTheCameraDepth) {
        WithDepthBackend([](WebGlRendererBackend& backend) { GpuDepth::ExpectAShadowedSceneToShowTheCameraDepth(backend); });
    }

    TEST(WebGlDepthPixelTest, ATargetOfAnotherSizeIsViewedAtItsOwn) {
        WithDepthBackend([](WebGlRendererBackend& backend) { GpuDepth::ExpectAViewOfATargetOfAnotherSize(backend); });
    }

    TEST(WebGlDepthPixelTest, AViewTurnedOffLeavesNoTrace) {
        WithDepthBackend([](WebGlRendererBackend& backend) { GpuDepth::ExpectNoTraceOfAViewTurnedOff(backend); });
    }

}  // namespace BECore::Tests
