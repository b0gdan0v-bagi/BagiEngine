#include <Common/GpuHdrCases.h>
#include <WebGl/WebGlTestSupport.h>

// A second colour format on the WebGL backend. The two shared cases that write shaders of their own (GpuHdr::ExpectAFloatTargetToKeepWhatAnEightBitOneClips()
// and ExpectAPipelineOfTheOtherFormatToBeRefused()) are not here: a page has no shader tool to build what a case writes at run time, so drawing
// into the float target with a shader is shown by the cases of the tonemap chain, which uses the engine's cooked ones, and sampling it here

namespace BECore::Tests {

    namespace {

        void WithHdrBackend(FunctionRef<void(WebGlRendererBackend& backend)> body) {
            WithWebGlBackend(GpuHdr::kWidth, GpuHdr::kHeight, body);
        }

    }  // namespace

    TEST(WebGlHdrPixelTest, TheDeviceDrawsIntoAFloatTargetAndNamesItsFormat) {
        WithHdrBackend([](WebGlRendererBackend& backend) { GpuHdr::ExpectTheDeviceToDrawIntoAFloatTarget(backend); });
    }

    TEST(WebGlHdrPixelTest, TheOutputClearColorIsTheFramesAndTheBoundTargets) {
        WithHdrBackend([](WebGlRendererBackend& backend) { GpuHdr::ExpectTheOutputClearColorToFollowTheFrameAndTheBoundTarget(backend); });
    }

    TEST(WebGlHdrPixelTest, AFloatTargetIsSampledByTheSpriteShader) {
        WithHdrBackend([](WebGlRendererBackend& backend) { GpuHdr::ExpectAFloatTargetToBeSampledByTheSpriteShader(backend); });
    }

    TEST(WebGlHdrPixelTest, ATargetNothingWroteIsNotSampled) {
        WithHdrBackend([](WebGlRendererBackend& backend) { GpuHdr::ExpectATargetNothingWroteNotToBeSampled(backend); });
    }

    TEST(WebGlHdrPixelTest, TheTargetOfTheOpenPassIsNotSampled) {
        WithHdrBackend([](WebGlRendererBackend& backend) { GpuHdr::ExpectTheTargetOfTheOpenPassNotToBeSampled(backend); });
    }

    TEST(WebGlHdrPixelTest, AcesTonemapsALitPictureAndSparesTheTwoD) {
        WithHdrBackend([](WebGlRendererBackend& backend) { GpuHdr::ExpectAcesToTonemapTheLitPictureAndSpareTheTwoD(backend); });
    }

    TEST(WebGlHdrPixelTest, AgxKeepsTheHighlightBelowWhiteAndTheOrderOfTheFaces) {
        WithHdrBackend([](WebGlRendererBackend& backend) { GpuHdr::ExpectAgxToKeepTheHighlightBelowWhiteAndTheOrderOfTheFaces(backend); });
    }

    TEST(WebGlHdrPixelTest, AFloatTargetIsNotBoundForTheTwoDDraws) {
        WithHdrBackend([](WebGlRendererBackend& backend) {
            const IntrusivePtr<IRenderTarget> target = backend.CreateColorTarget(GpuHdr::kTargetSize, GpuHdr::kTargetSize, ColorFormat::Rgba16Float);
            ASSERT_TRUE(target);
            const LogRecorder log;
            backend.BeginFrame(GpuHdr::kBackground);
            backend.SetRenderTarget(target.Get());
            // Still the back buffer: the 2D pipelines have its format
            EXPECT_EQ(backend.GetOutputWidth(), static_cast<float>(GpuHdr::kWidth));
            backend.Present();
            LogEvent::Flush();
            EXPECT_NE(log.Find(LogLevel::Error, {"SetRenderTarget", "colour format"}), nullptr);
        });
    }

}  // namespace BECore::Tests
