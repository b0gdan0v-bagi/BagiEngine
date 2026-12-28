#include <Common/GpuCases/GpuTestBackend.h>
#include <Common/GpuHdrCases.h>

// A second colour format and the tonemap chain: the pictures every GPU backend must give

namespace BECore::Tests {

    TEST(BE_GPU_SUITE(HdrPixelTest), TheDeviceDrawsIntoAFloatTargetAndNamesItsFormat) {
        GpuBackend::ForEach(GpuHdr::kWidth, GpuHdr::kHeight, [](IRenderer& backend) { GpuHdr::ExpectTheDeviceToDrawIntoAFloatTarget(backend); });
    }

    TEST(BE_GPU_SUITE(HdrPixelTest), TheOutputClearColorIsTheFramesAndTheBoundTargets) {
        GpuBackend::ForEach(GpuHdr::kWidth, GpuHdr::kHeight, [](IRenderer& backend) { GpuHdr::ExpectTheOutputClearColorToFollowTheFrameAndTheBoundTarget(backend); });
    }

    TEST(BE_GPU_SUITE(HdrPixelTest), AFloatTargetIsSampledByTheSpriteShader) {
        GpuBackend::ForEach(GpuHdr::kWidth, GpuHdr::kHeight, [](IRenderer& backend) { GpuHdr::ExpectAFloatTargetToBeSampledByTheSpriteShader(backend); });
    }

    TEST(BE_GPU_SUITE(HdrPixelTest), AFloatTargetKeepsWhatAnEightBitOneClipsAndALaterPassSamplesIt) {
        if (!GpuBackend::CompilesShaders()) {
            GTEST_SKIP() << GpuBackend::kNoShaderCompilerMessage;
        }
        GpuBackend::ForEach(GpuHdr::kWidth, GpuHdr::kHeight, [](IRenderer& backend) { GpuHdr::ExpectAFloatTargetToKeepWhatAnEightBitOneClips(backend); });
    }

    TEST(BE_GPU_SUITE(HdrPixelTest), APipelineOfTheOtherFormatIsRefusedInAPass) {
        if (!GpuBackend::CompilesShaders()) {
            GTEST_SKIP() << GpuBackend::kNoShaderCompilerMessage;
        }
        GpuBackend::ForEach(GpuHdr::kWidth, GpuHdr::kHeight, [](IRenderer& backend) { GpuHdr::ExpectAPipelineOfTheOtherFormatToBeRefused(backend); });
    }

    TEST(BE_GPU_SUITE(HdrPixelTest), ATargetNothingWroteIsNotSampled) {
        GpuBackend::ForEach(GpuHdr::kWidth, GpuHdr::kHeight, [](IRenderer& backend) { GpuHdr::ExpectATargetNothingWroteNotToBeSampled(backend); });
    }

    TEST(BE_GPU_SUITE(HdrPixelTest), TheTargetOfTheOpenPassIsNotSampled) {
        GpuBackend::ForEach(GpuHdr::kWidth, GpuHdr::kHeight, [](IRenderer& backend) { GpuHdr::ExpectTheTargetOfTheOpenPassNotToBeSampled(backend); });
    }

    TEST(BE_GPU_SUITE(HdrPixelTest), AcesTonemapsALitPictureAndSparesTheTwoD) {
        GpuBackend::ForEach(GpuHdr::kWidth, GpuHdr::kHeight, [](IRenderer& backend) { GpuHdr::ExpectAcesToTonemapTheLitPictureAndSpareTheTwoD(backend); });
    }

    TEST(BE_GPU_SUITE(HdrPixelTest), AgxKeepsTheHighlightBelowWhiteAndTheOrderOfTheFaces) {
        GpuBackend::ForEach(GpuHdr::kWidth, GpuHdr::kHeight, [](IRenderer& backend) { GpuHdr::ExpectAgxToKeepTheHighlightBelowWhiteAndTheOrderOfTheFaces(backend); });
    }

    TEST(BE_GPU_SUITE(HdrPixelTest), AFloatTargetIsNotBoundForTheTwoDDraws) {
        GpuBackend::ForEach(GpuHdr::kWidth, GpuHdr::kHeight, [](IRenderer& backend) { GpuHdr::ExpectAFloatTargetNotToBeBoundForTheTwoDDraws(backend); });
    }

}  // namespace BECore::Tests
