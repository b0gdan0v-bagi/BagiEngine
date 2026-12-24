#include <Common/GpuDepthCases.h>
#include <SdlGpu/SdlGpuTestSupport.h>

namespace BECore::Tests {

    namespace {

        void ForEachDepthBackend(FunctionRef<void(SdlGpuRendererBackend&)> body) {
            ForEachSdlGpuBackend(GpuHdr::kWidth, GpuHdr::kHeight, [&body](SdlGpuRendererBackend& backend, SdlGpuDriver) { body(backend); });
        }

    }  // namespace

    TEST(SdlGpuDepthPixelTest, TheDepthViewShowsTheDistances) {
        ForEachDepthBackend([](SdlGpuRendererBackend& backend) { GpuDepth::ExpectTheDepthViewToShowTheDistances(backend); });
    }

    TEST(SdlGpuDepthPixelTest, TheNormalsViewShowsEachTilt) {
        ForEachDepthBackend([](SdlGpuRendererBackend& backend) { GpuDepth::ExpectTheNormalsViewToShowEachTilt(backend); });
    }

    TEST(SdlGpuDepthPixelTest, SilhouettesKeepTheSurfaceNormal) {
        ForEachDepthBackend([](SdlGpuRendererBackend& backend) { GpuDepth::ExpectSilhouettesToKeepTheSurfaceNormal(backend); });
    }

    TEST(SdlGpuDepthPixelTest, OnlyMeshPixelsWriteDepth) {
        ForEachDepthBackend([](SdlGpuRendererBackend& backend) { GpuDepth::ExpectOnlyMeshPixelsToWriteDepth(backend); });
    }

    TEST(SdlGpuDepthPixelTest, AShadowedSceneShowsTheCameraDepth) {
        ForEachDepthBackend([](SdlGpuRendererBackend& backend) { GpuDepth::ExpectAShadowedSceneToShowTheCameraDepth(backend); });
    }

    TEST(SdlGpuDepthPixelTest, ATargetOfAnotherSizeIsViewedAtItsOwn) {
        ForEachDepthBackend([](SdlGpuRendererBackend& backend) { GpuDepth::ExpectAViewOfATargetOfAnotherSize(backend); });
    }

    TEST(SdlGpuDepthPixelTest, AViewTurnedOffLeavesNoTrace) {
        ForEachDepthBackend([](SdlGpuRendererBackend& backend) { GpuDepth::ExpectNoTraceOfAViewTurnedOff(backend); });
    }

}  // namespace BECore::Tests
