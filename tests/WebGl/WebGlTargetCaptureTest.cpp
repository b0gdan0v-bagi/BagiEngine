#include <Common/GpuCaptureCases.h>
#include <WebGl/WebGlTestSupport.h>

namespace BECore::Tests {

    using GpuPass::kHeight;
    using GpuPass::kWidth;

    TEST(WebGlTargetCaptureTest, ATargetCaptureHoldsTheTargetAtItsOwnSize) {
        WithWebGlBackend(kWidth, kHeight, [](WebGlRendererBackend& backend) { GpuCapture::ExpectATargetCaptureToHoldTheTargetAtItsOwnSize(backend); });
    }

    TEST(WebGlTargetCaptureTest, ATargetAndABackBufferRequestReplaceEachOther) {
        WithWebGlBackend(kWidth, kHeight, [](WebGlRendererBackend& backend) { GpuCapture::ExpectATargetAndABackBufferRequestToReplaceEachOther(backend); });
    }

    TEST(WebGlTargetCaptureTest, ATargetThatCannotBeReadIsAnError) {
        WithWebGlBackend(kWidth, kHeight, [](WebGlRendererBackend& backend) { GpuCapture::ExpectATargetThatCannotBeReadToBeAnError(backend); });
    }

    // The case destroys the backend, which leaves no context for WithWebGlBackend() to ask for errors
    TEST(WebGlTargetCaptureTest, DestroyAnswersAPendingTargetCapture) {
        EngineEnvironment::EnsureCoreServices();
        const IntrusivePtr<WebGlRendererBackend> backend = New<WebGlRendererBackend>();
        ASSERT_TRUE(backend->InitializeOffscreen(kWidth, kHeight));
        GpuCapture::ExpectDestroyToAnswerAPendingTargetCapture(*backend);
        backend->Destroy();
    }

}  // namespace BECore::Tests
