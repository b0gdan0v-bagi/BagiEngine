#include <Common/GpuLdrCases.h>
#include <SdlGpu/SdlGpuTestSupport.h>

namespace BECore::Tests {

    namespace {

        void ForEachLdrBackend(FunctionRef<void(SdlGpuRendererBackend&)> body) {
            ForEachSdlGpuBackend(GpuHdr::kWidth, GpuHdr::kHeight, [&body](SdlGpuRendererBackend& backend, SdlGpuDriver) { body(backend); });
        }

    }  // namespace

    TEST(SdlGpuLdrPixelTest, FxaaSmoothsTheEdgesOnly) {
        ForEachLdrBackend([](SdlGpuRendererBackend& backend) { GpuLdr::ExpectFxaaToSmoothTheEdgesOnly(backend); });
    }

    TEST(SdlGpuLdrPixelTest, ATableMapsTheColours) {
        ForEachLdrBackend([](SdlGpuRendererBackend& backend) { GpuLdr::ExpectATableToMapTheColours(backend); });
    }

    TEST(SdlGpuLdrPixelTest, TheVignetteDarkensTheCorners) {
        ForEachLdrBackend([](SdlGpuRendererBackend& backend) { GpuLdr::ExpectTheVignetteToDarkenTheCorners(backend); });
    }

    TEST(SdlGpuLdrPixelTest, AllTheStepsDrawTogether) {
        ForEachLdrBackend([](SdlGpuRendererBackend& backend) { GpuLdr::ExpectAllTheStepsToDrawTogether(backend); });
    }

    TEST(SdlGpuLdrPixelTest, AStepTurnedOffLeavesNoTrace) {
        ForEachLdrBackend([](SdlGpuRendererBackend& backend) { GpuLdr::ExpectAStepTurnedOffToLeaveNoTrace(backend); });
    }

}  // namespace BECore::Tests
