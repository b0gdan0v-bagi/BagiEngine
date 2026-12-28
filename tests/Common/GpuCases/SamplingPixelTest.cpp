#include <Common/GpuCases/GpuTestBackend.h>
#include <Common/GpuSamplingCases.h>

namespace BECore::Tests {

    namespace {

        void ForEachSamplingBackend(FunctionRef<void(IRenderer&)> body) {
            GpuBackend::ForEach(GpuSampling::kWidth, GpuSampling::kHeight, body);
        }

    }  // namespace

    TEST(BE_GPU_SUITE(SamplingPixelTest), EachWrapModeShowsItsTexelsPastTheEdges) {
        ForEachSamplingBackend([](IRenderer& backend) { GpuSampling::ExpectEachWrapModeToShowItsTexelsPastTheEdges(backend); });
    }

    // WebGPU keeps a group of textures over frames, so the two bindings have to be two groups
    TEST(BE_GPU_SUITE(SamplingPixelTest), ASamplingEndsWithItsBinding) {
        ForEachSamplingBackend([](IRenderer& backend) { GpuSampling::ExpectASamplingToEndWithItsBinding(backend); });
    }

    TEST(BE_GPU_SUITE(SamplingPixelTest), ATargetTextureClampsInASlotThatRepeated) {
        ForEachSamplingBackend([](IRenderer& backend) { GpuSampling::ExpectATargetTextureToClampInASlotThatRepeated(backend); });
    }

    TEST(BE_GPU_SUITE(SamplingPixelTest), AnisotropyKeepsTheStripesOfASqueezedQuad) {
        ForEachSamplingBackend([](IRenderer& backend) { GpuSampling::ExpectAnisotropyToKeepTheStripesOfASqueezedQuad(backend); });
    }

}  // namespace BECore::Tests
