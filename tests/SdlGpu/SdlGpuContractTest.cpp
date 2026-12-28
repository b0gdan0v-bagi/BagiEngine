#include <Common/GpuTargetContractCases.h>
#include <SdlGpu/SdlGpuTestSupport.h>

// The rules of the IRenderer contract that every backend with a GPU device follows, on every driver of the machine

namespace BECore::Tests {

    namespace {

        void ForEachContractBackend(FunctionRef<void(SdlGpuRendererBackend&)> body) {
            ForEachSdlGpuBackend(GpuPass::kWidth, GpuPass::kHeight, [&body](SdlGpuRendererBackend& backend, SdlGpuDriver) { body(backend); });
        }

    }  // namespace

    TEST(SdlGpuContractTest, ACallWithNoLiveTargetBindsNothing) {
        ForEachContractBackend([](SdlGpuRendererBackend& backend) { GpuTargetContract::ExpectACallWithNoLiveTargetToBindNothing(backend); });
    }

    TEST(SdlGpuContractTest, ATargetOfAnotherFormatIsNeitherBoundNorCaptured) {
        ForEachContractBackend([](SdlGpuRendererBackend& backend) { GpuTargetContract::ExpectATargetOfAnotherFormatToBeNeitherBoundNorCaptured(backend); });
    }

    TEST(SdlGpuContractTest, ATargetIsBoundOverAnotherAndAfterADraw) {
        ForEachContractBackend([](SdlGpuRendererBackend& backend) { GpuTargetContract::ExpectATargetToBeBoundOverAnotherAndAfterADraw(backend); });
    }

    TEST(SdlGpuContractTest, AnEmptyCallbackDropsThePendingRequest) {
        ForEachContractBackend([](SdlGpuRendererBackend& backend) { GpuTargetContract::ExpectAnEmptyCallbackToDropThePendingRequest(backend); });
    }

}  // namespace BECore::Tests
