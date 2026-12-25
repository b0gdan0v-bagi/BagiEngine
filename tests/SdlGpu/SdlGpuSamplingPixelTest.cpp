#include <Common/GpuSamplingCases.h>
#include <SdlGpu/SdlGpuTestSupport.h>

namespace BECore::Tests {

    namespace {

        void ForEachSamplingBackend(FunctionRef<void(SdlGpuRendererBackend&)> body) {
            ForEachSdlGpuBackend(GpuSampling::kWidth, GpuSampling::kHeight, [&body](SdlGpuRendererBackend& backend, SdlGpuDriver) { body(backend); });
        }

    }  // namespace

    TEST(SdlGpuSamplingPixelTest, EachWrapModeShowsItsTexelsPastTheEdges) {
        ForEachSamplingBackend([](SdlGpuRendererBackend& backend) { GpuSampling::ExpectEachWrapModeToShowItsTexelsPastTheEdges(backend); });
    }

    TEST(SdlGpuSamplingPixelTest, ASamplingEndsWithItsBinding) {
        ForEachSamplingBackend([](SdlGpuRendererBackend& backend) { GpuSampling::ExpectASamplingToEndWithItsBinding(backend); });
    }

    TEST(SdlGpuSamplingPixelTest, ATargetTextureClampsInASlotThatRepeated) {
        ForEachSamplingBackend([](SdlGpuRendererBackend& backend) { GpuSampling::ExpectATargetTextureToClampInASlotThatRepeated(backend); });
    }

    TEST(SdlGpuSamplingPixelTest, AnisotropyKeepsTheStripesOfASqueezedQuad) {
        ForEachSamplingBackend([](SdlGpuRendererBackend& backend) { GpuSampling::ExpectAnisotropyToKeepTheStripesOfASqueezedQuad(backend); });
    }

}  // namespace BECore::Tests
