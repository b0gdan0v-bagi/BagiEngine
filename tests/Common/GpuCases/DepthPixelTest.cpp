#include <Common/GpuCases/GpuTestBackend.h>
#include <Common/GpuDepthCases.h>

// The cases need no shader of their own: a page has the shaders of the two views and the post chain cooked by the desktop build

namespace BECore::Tests {

    namespace {

        void ForEachDepthBackend(FunctionRef<void(IRenderer&)> body) {
            GpuBackend::ForEach(GpuHdr::kWidth, GpuHdr::kHeight, body);
        }

    }  // namespace

    TEST(BE_GPU_SUITE(DepthPixelTest), TheDepthViewShowsTheDistances) {
        ForEachDepthBackend([](IRenderer& backend) { GpuDepth::ExpectTheDepthViewToShowTheDistances(backend); });
    }

    TEST(BE_GPU_SUITE(DepthPixelTest), TheNormalsViewShowsEachTilt) {
        ForEachDepthBackend([](IRenderer& backend) { GpuDepth::ExpectTheNormalsViewToShowEachTilt(backend); });
    }

    TEST(BE_GPU_SUITE(DepthPixelTest), SilhouettesKeepTheSurfaceNormal) {
        ForEachDepthBackend([](IRenderer& backend) { GpuDepth::ExpectSilhouettesToKeepTheSurfaceNormal(backend); });
    }

    TEST(BE_GPU_SUITE(DepthPixelTest), OnlyMeshPixelsWriteDepth) {
        ForEachDepthBackend([](IRenderer& backend) { GpuDepth::ExpectOnlyMeshPixelsToWriteDepth(backend); });
    }

    TEST(BE_GPU_SUITE(DepthPixelTest), AShadowedSceneShowsTheCameraDepth) {
        ForEachDepthBackend([](IRenderer& backend) { GpuDepth::ExpectAShadowedSceneToShowTheCameraDepth(backend); });
    }

    TEST(BE_GPU_SUITE(DepthPixelTest), ATargetOfAnotherSizeIsViewedAtItsOwn) {
        ForEachDepthBackend([](IRenderer& backend) { GpuDepth::ExpectAViewOfATargetOfAnotherSize(backend); });
    }

    TEST(BE_GPU_SUITE(DepthPixelTest), AViewTurnedOffLeavesNoTrace) {
        ForEachDepthBackend([](IRenderer& backend) { GpuDepth::ExpectNoTraceOfAViewTurnedOff(backend); });
    }

}  // namespace BECore::Tests
