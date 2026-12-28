#include <Common/GpuCases/GpuTestBackend.h>
#include <Common/GpuScaleCases.h>

// The cases need no shader of their own: a page has the shaders of the upscale, FXAA and the tonemap cooked by the desktop build

namespace BECore::Tests {

    namespace {

        void ForEachScaleBackend(FunctionRef<void(IRenderer&)> body) {
            GpuBackend::ForEach(GpuHdr::kWidth, GpuHdr::kHeight, body);
        }

    }  // namespace

    TEST(BE_GPU_SUITE(ScalePixelTest), AScaledPictureStandsWhereTheWholeOneDoes) {
        ForEachScaleBackend([](IRenderer& backend) { GpuScale::ExpectAScaledPictureWhereTheWholeOneIs(backend); });
    }

    TEST(BE_GPU_SUITE(ScalePixelTest), TheScaledPostChainStandsWhereTheWholeOneDoes) {
        ForEachScaleBackend([](IRenderer& backend) { GpuScale::ExpectAScaledPostChainWhereTheWholeOneIs(backend); });
    }

    TEST(BE_GPU_SUITE(ScalePixelTest), TheTwoDStaysSharpOverAScaledPicture) {
        ForEachScaleBackend([](IRenderer& backend) { GpuScale::ExpectTheTwoDToStaySharpOverAScaledPicture(backend); });
    }

    TEST(BE_GPU_SUITE(ScalePixelTest), AScaledPictureFillsABoundTarget) {
        ForEachScaleBackend([](IRenderer& backend) { GpuScale::ExpectAScaledPictureInABoundTarget(backend); });
    }

}  // namespace BECore::Tests
