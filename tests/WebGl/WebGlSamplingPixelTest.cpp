#include <Common/GpuSamplingCases.h>
#include <WebGl/WebGlTestSupport.h>

// The sampling of IGpuDevice::SetTexture() on the WebGL backend: the pictures of the other GPU backends

namespace BECore::Tests {

    namespace {

        void WithSamplingBackend(FunctionRef<void(WebGlRendererBackend& backend)> body) {
            WithWebGlBackend(GpuSampling::kWidth, GpuSampling::kHeight, body);
        }

    }  // namespace

    TEST(WebGlSamplingPixelTest, EachWrapModeShowsItsTexelsPastTheEdges) {
        WithSamplingBackend([](WebGlRendererBackend& backend) { GpuSampling::ExpectEachWrapModeToShowItsTexelsPastTheEdges(backend); });
    }

    TEST(WebGlSamplingPixelTest, ASamplingEndsWithItsBinding) {
        WithSamplingBackend([](WebGlRendererBackend& backend) { GpuSampling::ExpectASamplingToEndWithItsBinding(backend); });
    }

    TEST(WebGlSamplingPixelTest, ATargetTextureClampsInASlotThatRepeated) {
        WithSamplingBackend([](WebGlRendererBackend& backend) { GpuSampling::ExpectATargetTextureToClampInASlotThatRepeated(backend); });
    }

    TEST(WebGlSamplingPixelTest, AnisotropyKeepsTheStripesOfASqueezedQuad) {
        WithSamplingBackend([](WebGlRendererBackend& backend) { GpuSampling::ExpectAnisotropyToKeepTheStripesOfASqueezedQuad(backend); });
    }

    // A sampler object overrides the parameters of whatever texture its unit holds next, one of ImGui or of the present included
    TEST(WebGlSamplingPixelTest, NoSamplerObjectStaysInAUnitAfterItsPass) {
        WithSamplingBackend([](WebGlRendererBackend& backend) {
            const GpuSampling::Painter painter(backend);
            const IntrusivePtr<ITexture> picture = GpuSampling::MakeTexelPicture(backend);
            ASSERT_TRUE(painter.pipeline && picture);
            CaptureFrame(backend, GpuSampling::kBackground, [&] {
                painter.BeginPass();
                painter.device->SetTexture(0, *picture, TextureSampling{{TextureWrap::Repeat, TextureWrap::Repeat}});
                painter.DrawTiles(0);
                GLint sampler = 0;
                glActiveTexture(GL_TEXTURE0);
                glGetIntegerv(GL_SAMPLER_BINDING, &sampler);
                EXPECT_NE(sampler, 0);
                painter.device->EndPass();
                glGetIntegerv(GL_SAMPLER_BINDING, &sampler);
                EXPECT_EQ(sampler, 0);
            });
        });
    }

}  // namespace BECore::Tests
