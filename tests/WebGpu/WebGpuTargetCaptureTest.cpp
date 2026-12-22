#include <Common/GpuCaptureCases.h>
#include <WebGpu/WebGpuTestSupport.h>

namespace BECore::Tests {

    using GpuPass::kHeight;
    using GpuPass::kWidth;

    // Targets smaller and larger than the back buffer, whose rows do not fill the alignment of a read-back, each let go by its owner before
    // the frame that captures it ends
    TEST(WebGpuTargetCaptureTest, ATargetCaptureHoldsTheClearedTargetAtItsOwnSizeWithItsAlpha) {
        WithWebGpuBackend(kWidth, kHeight, [](WebGpuRendererBackend& backend) {
            const Color translucent{40, 80, 120, 128};
            for (const auto& [width, height] : {Pair<uint32_t, uint32_t>{kWidth / 2, kHeight / 4}, {kWidth * 3, kHeight * 2}}) {
                SCOPED_TRACE(::testing::Message() << "a target of " << width << " x " << height);
                IntrusivePtr<IRenderTarget> target = backend.CreateRenderTarget(width, height);
                ASSERT_TRUE(target);
                Optional<CaptureResult> answer;

                backend.BeginFrame(GpuPass::kBackground);
                backend.RequestTargetCapture(target, GpuCapture::Into(answer));
                backend.Clear(translucent);
                backend.SetRenderTarget(target.Get());
                backend.UnsetRenderTarget();
                target = {};
                backend.Present();
                backend.WaitIdle();

                ASSERT_TRUE(answer.has_value());
                ASSERT_TRUE(answer->has_value()) << answer->error().c_str();
                EXPECT_EQ((*answer)->width, width);
                EXPECT_EQ((*answer)->height, height);
                EXPECT_EQ((*answer)->rgba.size(), size_t{width} * height * kPixelChannels);
                ExpectPixel(**answer, 0, 0, translucent);
                ExpectPixel(**answer, width - 1, height - 1, translucent);
            }
        });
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
