#include <Common/GpuHdrCases.h>
#include <SdlGpu/SdlGpuTestSupport.h>

namespace BECore::Tests {

    namespace {

        void ForEachHdrBackend(FunctionRef<void(SdlGpuRendererBackend&)> body) {
            ForEachSdlGpuBackend(GpuHdr::kWidth, GpuHdr::kHeight, [&body](SdlGpuRendererBackend& backend, SdlGpuDriver) { body(backend); });
        }

    }  // namespace

    TEST(SdlGpuHdrPixelTest, TheDeviceDrawsIntoAFloatTargetAndNamesItsFormat) {
        ForEachHdrBackend([](SdlGpuRendererBackend& backend) { GpuHdr::ExpectTheDeviceToDrawIntoAFloatTarget(backend); });
    }

    TEST(SdlGpuHdrPixelTest, TheOutputClearColorIsTheFramesAndTheBoundTargets) {
        ForEachHdrBackend([](SdlGpuRendererBackend& backend) { GpuHdr::ExpectTheOutputClearColorToFollowTheFrameAndTheBoundTarget(backend); });
    }

    TEST(SdlGpuHdrPixelTest, AFloatTargetIsSampledByTheSpriteShader) {
        ForEachHdrBackend([](SdlGpuRendererBackend& backend) { GpuHdr::ExpectAFloatTargetToBeSampledByTheSpriteShader(backend); });
    }

    TEST(SdlGpuHdrPixelTest, AFloatTargetKeepsWhatAnEightBitOneClipsAndALaterPassSamplesIt) {
        ForEachHdrBackend([](SdlGpuRendererBackend& backend) { GpuHdr::ExpectAFloatTargetToKeepWhatAnEightBitOneClips(backend); });
    }

    TEST(SdlGpuHdrPixelTest, APipelineOfTheOtherFormatIsRefusedInAPass) {
        ForEachHdrBackend([](SdlGpuRendererBackend& backend) { GpuHdr::ExpectAPipelineOfTheOtherFormatToBeRefused(backend); });
    }

    TEST(SdlGpuHdrPixelTest, ATargetNothingWroteIsNotSampled) {
        ForEachHdrBackend([](SdlGpuRendererBackend& backend) { GpuHdr::ExpectATargetNothingWroteNotToBeSampled(backend); });
    }

    TEST(SdlGpuHdrPixelTest, TheTargetOfTheOpenPassIsNotSampled) {
        ForEachHdrBackend([](SdlGpuRendererBackend& backend) { GpuHdr::ExpectTheTargetOfTheOpenPassNotToBeSampled(backend); });
    }

    TEST(SdlGpuHdrPixelTest, AcesTonemapsALitPictureAndSparesTheTwoD) {
        ForEachHdrBackend([](SdlGpuRendererBackend& backend) { GpuHdr::ExpectAcesToTonemapTheLitPictureAndSpareTheTwoD(backend); });
    }

    TEST(SdlGpuHdrPixelTest, AgxKeepsTheHighlightBelowWhiteAndTheOrderOfTheFaces) {
        ForEachHdrBackend([](SdlGpuRendererBackend& backend) { GpuHdr::ExpectAgxToKeepTheHighlightBelowWhiteAndTheOrderOfTheFaces(backend); });
    }

}  // namespace BECore::Tests
