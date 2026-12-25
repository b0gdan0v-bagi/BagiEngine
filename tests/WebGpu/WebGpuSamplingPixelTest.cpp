#include <Common/GpuSamplingCases.h>
#include <WebGpu/WebGpuTestSupport.h>

// The sampling of IGpuDevice::SetTexture() on the WebGPU backend: the pictures of the other GPU backends

namespace BECore::Tests {

    namespace {

        void WithSamplingBackend(FunctionRef<void(WebGpuRendererBackend& backend)> body) {
            WithWebGpuBackend(GpuSampling::kWidth, GpuSampling::kHeight, body);
        }

    }  // namespace

    TEST(WebGpuSamplingPixelTest, EachWrapModeShowsItsTexelsPastTheEdges) {
        WithSamplingBackend([](WebGpuRendererBackend& backend) { GpuSampling::ExpectEachWrapModeToShowItsTexelsPastTheEdges(backend); });
    }

    // A group of textures is kept over frames, so the two bindings have to be two groups
    TEST(WebGpuSamplingPixelTest, ASamplingEndsWithItsBinding) {
        WithSamplingBackend([](WebGpuRendererBackend& backend) { GpuSampling::ExpectASamplingToEndWithItsBinding(backend); });
    }

    TEST(WebGpuSamplingPixelTest, ATargetTextureClampsInASlotThatRepeated) {
        WithSamplingBackend([](WebGpuRendererBackend& backend) { GpuSampling::ExpectATargetTextureToClampInASlotThatRepeated(backend); });
    }

    TEST(WebGpuSamplingPixelTest, AnisotropyKeepsTheStripesOfASqueezedQuad) {
        WithSamplingBackend([](WebGpuRendererBackend& backend) { GpuSampling::ExpectAnisotropyToKeepTheStripesOfASqueezedQuad(backend); });
    }

}  // namespace BECore::Tests
