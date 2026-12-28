#include <Common/GpuCaptureCases.h>
#include <Common/GpuCases/GpuTestBackend.h>

namespace BECore::Tests {

    TEST(BE_GPU_SUITE(TargetCaptureTest), ATargetCaptureHoldsTheTargetAtItsOwnSize) {
        GpuBackend::ForEach(GpuPass::kWidth, GpuPass::kHeight, [](IRenderer& renderer) { GpuCapture::ExpectATargetCaptureToHoldTheTargetAtItsOwnSize(renderer); });
    }

    TEST(BE_GPU_SUITE(TargetCaptureTest), ATargetAndABackBufferRequestReplaceEachOther) {
        GpuBackend::ForEach(GpuPass::kWidth, GpuPass::kHeight, [](IRenderer& renderer) { GpuCapture::ExpectATargetAndABackBufferRequestToReplaceEachOther(renderer); });
    }

    TEST(BE_GPU_SUITE(TargetCaptureTest), ATargetThatCannotBeReadIsAnError) {
        GpuBackend::ForEach(GpuPass::kWidth, GpuPass::kHeight, [](IRenderer& renderer) { GpuCapture::ExpectATargetThatCannotBeReadToBeAnError(renderer); });
    }

    TEST(BE_GPU_SUITE(TargetCaptureTest), DestroyAnswersAPendingTargetCapture) {
        GpuBackend::ForEach(GpuPass::kWidth, GpuPass::kHeight, [](IRenderer& renderer) { GpuCapture::ExpectDestroyToAnswerAPendingTargetCapture(renderer); });
    }

}  // namespace BECore::Tests
