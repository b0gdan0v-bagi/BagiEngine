#include <Common/GpuCases/GpuTestBackend.h>
#include <Common/GpuLdrCases.h>

// The cases need no shader of their own: a page has the shaders of the LDR steps and the tonemap cooked by the desktop build

namespace BECore::Tests {

    namespace {

        void ForEachLdrBackend(FunctionRef<void(IRenderer&)> body) {
            GpuBackend::ForEach(GpuHdr::kWidth, GpuHdr::kHeight, body);
        }

    }  // namespace

    TEST(BE_GPU_SUITE(LdrPixelTest), FxaaSmoothsTheEdgesOnly) {
        ForEachLdrBackend([](IRenderer& backend) { GpuLdr::ExpectFxaaToSmoothTheEdgesOnly(backend); });
    }

    TEST(BE_GPU_SUITE(LdrPixelTest), ATableMapsTheColours) {
        ForEachLdrBackend([](IRenderer& backend) { GpuLdr::ExpectATableToMapTheColours(backend); });
    }

    TEST(BE_GPU_SUITE(LdrPixelTest), TheVignetteDarkensTheCorners) {
        ForEachLdrBackend([](IRenderer& backend) { GpuLdr::ExpectTheVignetteToDarkenTheCorners(backend); });
    }

    TEST(BE_GPU_SUITE(LdrPixelTest), AllTheStepsDrawTogether) {
        ForEachLdrBackend([](IRenderer& backend) { GpuLdr::ExpectAllTheStepsToDrawTogether(backend); });
    }

    TEST(BE_GPU_SUITE(LdrPixelTest), AStepTurnedOffLeavesNoTrace) {
        ForEachLdrBackend([](IRenderer& backend) { GpuLdr::ExpectAStepTurnedOffToLeaveNoTrace(backend); });
    }

}  // namespace BECore::Tests
