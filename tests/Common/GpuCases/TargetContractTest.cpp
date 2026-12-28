#include <Common/GpuCases/GpuTestBackend.h>
#include <Common/GpuTargetContractCases.h>

namespace BECore::Tests {

    TEST(BE_GPU_SUITE(TargetContractTest), ACallWithNoLiveTargetBindsNothing) {
        GpuBackend::ForEach(GpuPass::kWidth, GpuPass::kHeight, [](IRenderer& renderer) { GpuTargetContract::ExpectACallWithNoLiveTargetToBindNothing(renderer); });
    }

    TEST(BE_GPU_SUITE(TargetContractTest), ATargetOfAnotherFormatIsNeitherBoundNorCaptured) {
        GpuBackend::ForEach(GpuPass::kWidth, GpuPass::kHeight, [](IRenderer& renderer) { GpuTargetContract::ExpectATargetOfAnotherFormatToBeNeitherBoundNorCaptured(renderer); });
    }

    TEST(BE_GPU_SUITE(TargetContractTest), ATargetIsBoundOverAnotherAndAfterADraw) {
        GpuBackend::ForEach(GpuPass::kWidth, GpuPass::kHeight, [](IRenderer& renderer) { GpuTargetContract::ExpectATargetToBeBoundOverAnotherAndAfterADraw(renderer); });
    }

    TEST(BE_GPU_SUITE(TargetContractTest), TheOutputHasASizeFromTheStartToDestroy) {
        GpuBackend::ForEach(GpuPass::kWidth, GpuPass::kHeight, [](IRenderer& renderer) { GpuTargetContract::ExpectTheOutputToHaveASizeFromTheStartToDestroy(renderer); });
    }

    TEST(BE_GPU_SUITE(TargetContractTest), AnEmptyCallbackDropsThePendingRequest) {
        GpuBackend::ForEach(GpuPass::kWidth, GpuPass::kHeight, [](IRenderer& renderer) { GpuTargetContract::ExpectAnEmptyCallbackToDropThePendingRequest(renderer); });
    }

}  // namespace BECore::Tests
