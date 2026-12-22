#include <Common/GpuLdrCases.h>
#include <WebGpu/WebGpuTestSupport.h>

// The LDR steps of the post chain on the WebGPU backend. The cases need no shader of their own: the four LDR shaders and the tonemap come cooked
// from the desktop build, as for GpuHdr's tonemap cases

namespace BECore::Tests {

    namespace {

        void WithLdrBackend(FunctionRef<void(WebGpuRendererBackend& backend)> body) {
            WithWebGpuBackend(GpuHdr::kWidth, GpuHdr::kHeight, body);
        }

    }  // namespace

    TEST(WebGpuLdrPixelTest, FxaaSmoothsTheEdgesOnly) {
        WithLdrBackend([](WebGpuRendererBackend& backend) { GpuLdr::ExpectFxaaToSmoothTheEdgesOnly(backend); });
    }

    TEST(WebGpuLdrPixelTest, ATableMapsTheColours) {
        WithLdrBackend([](WebGpuRendererBackend& backend) { GpuLdr::ExpectATableToMapTheColours(backend); });
    }

    TEST(WebGpuLdrPixelTest, TheVignetteDarkensTheCorners) {
        WithLdrBackend([](WebGpuRendererBackend& backend) { GpuLdr::ExpectTheVignetteToDarkenTheCorners(backend); });
    }

    TEST(WebGpuLdrPixelTest, AllTheStepsDrawTogether) {
        WithLdrBackend([](WebGpuRendererBackend& backend) { GpuLdr::ExpectAllTheStepsToDrawTogether(backend); });
    }

    TEST(WebGpuLdrPixelTest, AStepTurnedOffLeavesNoTrace) {
        WithLdrBackend([](WebGpuRendererBackend& backend) { GpuLdr::ExpectAStepTurnedOffToLeaveNoTrace(backend); });
    }

}  // namespace BECore::Tests
