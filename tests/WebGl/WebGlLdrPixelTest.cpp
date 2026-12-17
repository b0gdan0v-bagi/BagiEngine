#include <Common/GpuLdrCases.h>
#include <WebGl/WebGlTestSupport.h>

// The LDR steps of the post chain on the WebGL backend. The cases need no shader of their own: the four LDR shaders and the tonemap come cooked
// from the desktop build, as for GpuHdr's tonemap cases

namespace BECore::Tests {

    namespace {

        void WithLdrBackend(FunctionRef<void(WebGlRendererBackend& backend)> body) {
            WithWebGlBackend(GpuHdr::kWidth, GpuHdr::kHeight, body);
        }

    }  // namespace

    TEST(WebGlLdrPixelTest, FxaaSmoothsTheEdgesOnly) {
        WithLdrBackend([](WebGlRendererBackend& backend) { GpuLdr::ExpectFxaaToSmoothTheEdgesOnly(backend); });
    }

    TEST(WebGlLdrPixelTest, ATableMapsTheColours) {
        WithLdrBackend([](WebGlRendererBackend& backend) { GpuLdr::ExpectATableToMapTheColours(backend); });
    }

    TEST(WebGlLdrPixelTest, TheVignetteDarkensTheCorners) {
        WithLdrBackend([](WebGlRendererBackend& backend) { GpuLdr::ExpectTheVignetteToDarkenTheCorners(backend); });
    }

    TEST(WebGlLdrPixelTest, AllTheStepsDrawTogether) {
        WithLdrBackend([](WebGlRendererBackend& backend) { GpuLdr::ExpectAllTheStepsToDrawTogether(backend); });
    }

    TEST(WebGlLdrPixelTest, AStepTurnedOffLeavesNoTrace) {
        WithLdrBackend([](WebGlRendererBackend& backend) { GpuLdr::ExpectAStepTurnedOffToLeaveNoTrace(backend); });
    }

}  // namespace BECore::Tests
