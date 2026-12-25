#include <Common/GpuHdrCases.h>
#include <CoreVulkan/VulkanRendererBackend.h>
#include <Vulkan/VulkanTestSupport.h>

namespace BECore::Tests {

    TEST(VulkanGpuHdrPixelTest, TheDeviceDrawsIntoAFloatTargetAndNamesItsFormat) {
        ForEachOffscreenBackend(GpuHdr::kWidth, GpuHdr::kHeight, [](VulkanRendererBackend& backend) { GpuHdr::ExpectTheDeviceToDrawIntoAFloatTarget(backend); });
    }

    TEST(VulkanGpuHdrPixelTest, TheOutputClearColorIsTheFramesAndTheBoundTargets) {
        ForEachOffscreenBackend(GpuHdr::kWidth, GpuHdr::kHeight, [](VulkanRendererBackend& backend) { GpuHdr::ExpectTheOutputClearColorToFollowTheFrameAndTheBoundTarget(backend); });
    }

    TEST(VulkanGpuHdrPixelTest, AFloatTargetIsSampledByTheSpriteShader) {
        ForEachOffscreenBackend(GpuHdr::kWidth, GpuHdr::kHeight, [](VulkanRendererBackend& backend) { GpuHdr::ExpectAFloatTargetToBeSampledByTheSpriteShader(backend); });
    }

    TEST(VulkanGpuHdrPixelTest, AFloatTargetKeepsWhatAnEightBitOneClipsAndALaterPassSamplesIt) {
        ForEachOffscreenBackend(GpuHdr::kWidth, GpuHdr::kHeight, [](VulkanRendererBackend& backend) { GpuHdr::ExpectAFloatTargetToKeepWhatAnEightBitOneClips(backend); });
    }

    TEST(VulkanGpuHdrPixelTest, APipelineOfTheOtherFormatIsRefusedInAPass) {
        ForEachOffscreenBackend(GpuHdr::kWidth, GpuHdr::kHeight, [](VulkanRendererBackend& backend) { GpuHdr::ExpectAPipelineOfTheOtherFormatToBeRefused(backend); });
    }

    TEST(VulkanGpuHdrPixelTest, ATargetNothingWroteIsNotSampled) {
        ForEachOffscreenBackend(GpuHdr::kWidth, GpuHdr::kHeight, [](VulkanRendererBackend& backend) { GpuHdr::ExpectATargetNothingWroteNotToBeSampled(backend); });
    }

    TEST(VulkanGpuHdrPixelTest, TheTargetOfTheOpenPassIsNotSampled) {
        ForEachOffscreenBackend(GpuHdr::kWidth, GpuHdr::kHeight, [](VulkanRendererBackend& backend) { GpuHdr::ExpectTheTargetOfTheOpenPassNotToBeSampled(backend); });
    }

    TEST(VulkanGpuHdrPixelTest, AcesTonemapsALitPictureAndSparesTheTwoD) {
        ForEachOffscreenBackend(GpuHdr::kWidth, GpuHdr::kHeight, [](VulkanRendererBackend& backend) { GpuHdr::ExpectAcesToTonemapTheLitPictureAndSpareTheTwoD(backend); });
    }

    TEST(VulkanGpuHdrPixelTest, AgxKeepsTheHighlightBelowWhiteAndTheOrderOfTheFaces) {
        ForEachOffscreenBackend(GpuHdr::kWidth, GpuHdr::kHeight, [](VulkanRendererBackend& backend) { GpuHdr::ExpectAgxToKeepTheHighlightBelowWhiteAndTheOrderOfTheFaces(backend); });
    }

}  // namespace BECore::Tests
