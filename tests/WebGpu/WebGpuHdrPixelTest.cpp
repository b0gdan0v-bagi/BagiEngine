#include <Common/GpuHdrCases.h>
#include <WebGpu/WebGpuTestSupport.h>

// A second colour format on the WebGPU backend. The two shared cases that write shaders of their own (GpuHdr::ExpectAFloatTargetToKeepWhatAnEightBitOneClips()
// and ExpectAPipelineOfTheOtherFormatToBeRefused()) are not here: a page has no shader tool to build what a case writes at run time, so drawing
// into the float target with a shader is shown by the cases of the tonemap chain, which uses the engine's cooked ones, and sampling it here

namespace BECore::Tests {

    namespace {

        void WithHdrBackend(FunctionRef<void(WebGpuRendererBackend& backend)> body) {
            WithWebGpuBackend(GpuHdr::kWidth, GpuHdr::kHeight, body);
        }

    }  // namespace

    TEST(WebGpuHdrPixelTest, TheDeviceDrawsIntoAFloatTargetAndNamesItsFormat) {
        WithHdrBackend([](WebGpuRendererBackend& backend) { GpuHdr::ExpectTheDeviceToDrawIntoAFloatTarget(backend); });
    }

    TEST(WebGpuHdrPixelTest, TheOutputClearColorIsTheFramesAndTheBoundTargets) {
        WithHdrBackend([](WebGpuRendererBackend& backend) { GpuHdr::ExpectTheOutputClearColorToFollowTheFrameAndTheBoundTarget(backend); });
    }

    TEST(WebGpuHdrPixelTest, AFloatTargetIsSampledByTheSpriteShader) {
        WithHdrBackend([](WebGpuRendererBackend& backend) { GpuHdr::ExpectAFloatTargetToBeSampledByTheSpriteShader(backend); });
    }

    TEST(WebGpuHdrPixelTest, ATargetNothingWroteIsNotSampled) {
        WithHdrBackend([](WebGpuRendererBackend& backend) { GpuHdr::ExpectATargetNothingWroteNotToBeSampled(backend); });
    }

    TEST(WebGpuHdrPixelTest, TheTargetOfTheOpenPassIsNotSampled) {
        WithHdrBackend([](WebGpuRendererBackend& backend) { GpuHdr::ExpectTheTargetOfTheOpenPassNotToBeSampled(backend); });
    }

    TEST(WebGpuHdrPixelTest, AcesTonemapsALitPictureAndSparesTheTwoD) {
        WithHdrBackend([](WebGpuRendererBackend& backend) { GpuHdr::ExpectAcesToTonemapTheLitPictureAndSpareTheTwoD(backend); });
    }

    TEST(WebGpuHdrPixelTest, AgxKeepsTheHighlightBelowWhiteAndTheOrderOfTheFaces) {
        WithHdrBackend([](WebGpuRendererBackend& backend) { GpuHdr::ExpectAgxToKeepTheHighlightBelowWhiteAndTheOrderOfTheFaces(backend); });
    }

    TEST(WebGpuHdrPixelTest, AFloatTargetIsNotBoundForTheTwoDDraws) {
        WithHdrBackend([](WebGpuRendererBackend& backend) {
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
