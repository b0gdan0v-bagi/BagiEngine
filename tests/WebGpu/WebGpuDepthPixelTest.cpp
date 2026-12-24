#include <Common/GpuDepthCases.h>
#include <WebGpu/WebGpuTestSupport.h>

// The depth of the lit pass on the WebGPU backend. The cases need no shader of their own: the two views and the post chain come cooked from the
// desktop build, as for GpuHdr's tonemap cases

namespace BECore::Tests {

    namespace {

        void WithDepthBackend(FunctionRef<void(WebGpuRendererBackend& backend)> body) {
            WithWebGpuBackend(GpuHdr::kWidth, GpuHdr::kHeight, body);
        }

    }  // namespace

    TEST(WebGpuDepthPixelTest, TheDepthViewShowsTheDistances) {
        WithDepthBackend([](WebGpuRendererBackend& backend) { GpuDepth::ExpectTheDepthViewToShowTheDistances(backend); });
    }

    TEST(WebGpuDepthPixelTest, TheNormalsViewShowsEachTilt) {
        WithDepthBackend([](WebGpuRendererBackend& backend) { GpuDepth::ExpectTheNormalsViewToShowEachTilt(backend); });
    }

    TEST(WebGpuDepthPixelTest, SilhouettesKeepTheSurfaceNormal) {
        WithDepthBackend([](WebGpuRendererBackend& backend) { GpuDepth::ExpectSilhouettesToKeepTheSurfaceNormal(backend); });
    }

    TEST(WebGpuDepthPixelTest, OnlyMeshPixelsWriteDepth) {
        WithDepthBackend([](WebGpuRendererBackend& backend) { GpuDepth::ExpectOnlyMeshPixelsToWriteDepth(backend); });
    }

    TEST(WebGpuDepthPixelTest, AShadowedSceneShowsTheCameraDepth) {
        WithDepthBackend([](WebGpuRendererBackend& backend) { GpuDepth::ExpectAShadowedSceneToShowTheCameraDepth(backend); });
    }

    TEST(WebGpuDepthPixelTest, ATargetOfAnotherSizeIsViewedAtItsOwn) {
        WithDepthBackend([](WebGpuRendererBackend& backend) { GpuDepth::ExpectAViewOfATargetOfAnotherSize(backend); });
    }

    TEST(WebGpuDepthPixelTest, AViewTurnedOffLeavesNoTrace) {
        WithDepthBackend([](WebGpuRendererBackend& backend) { GpuDepth::ExpectNoTraceOfAViewTurnedOff(backend); });
    }

}  // namespace BECore::Tests
