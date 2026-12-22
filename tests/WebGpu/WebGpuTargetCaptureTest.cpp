#include <Common/GpuCaptureCases.h>
#include <WebGpu/WebGpuTestSupport.h>

namespace BECore::Tests {

    using GpuPass::kHeight;
    using GpuPass::kWidth;

    TEST(WebGpuTargetCaptureTest, ATargetCaptureHoldsTheTargetAtItsOwnSize) {
        WithWebGpuBackend(kWidth, kHeight, [](WebGpuRendererBackend& backend) { GpuCapture::ExpectATargetCaptureToHoldTheTargetAtItsOwnSize(backend); });
    }

    TEST(WebGpuTargetCaptureTest, ATargetAndABackBufferRequestReplaceEachOther) {
        WithWebGpuBackend(kWidth, kHeight, [](WebGpuRendererBackend& backend) { GpuCapture::ExpectATargetAndABackBufferRequestToReplaceEachOther(backend); });
    }

    TEST(WebGpuTargetCaptureTest, ATargetThatCannotBeReadIsAnError) {
        WithWebGpuBackend(kWidth, kHeight, [](WebGpuRendererBackend& backend) { GpuCapture::ExpectATargetThatCannotBeReadToBeAnError(backend); });
    }

    TEST(WebGpuTargetCaptureTest, DestroyAnswersAPendingTargetCapture) {
        WithWebGpuBackend(kWidth, kHeight, [](WebGpuRendererBackend& backend) { GpuCapture::ExpectDestroyToAnswerAPendingTargetCapture(backend); });
    }

}  // namespace BECore::Tests
