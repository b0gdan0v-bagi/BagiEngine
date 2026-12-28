#include <BECore/Renderer/IRenderTarget.h>
#include <WebGpu/WebGpuTestSupport.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kSide = 32;
        constexpr uint32_t kTextureWidth = 8;
        constexpr uint32_t kTextureHeight = 4;
        const Color kBackground{10, 20, 30, 255};

    }  // namespace

    // A destroyed texture fails the whole submit that names it: the frame's commands, which name the target, are not submitted yet when its
    // last holder lets it go
    TEST(WebGpuResourceTest, AResourceReleasedInTheFrameThatDrewIntoItFailsNothing) {
        WithWebGpuBackend(kSide, kSide, [](WebGpuRendererBackend& backend) {
            IntrusivePtr<IRenderTarget> target = backend.CreateRenderTarget(kTextureWidth, kTextureHeight);
            ASSERT_TRUE(target);
            const PixelBuffer back = CaptureFrame(backend, kBackground, [&] {
                backend.SetRenderTarget(target.Get());
                backend.UnsetRenderTarget();
                target = {};
            });
            ExpectPixel(back, 0, 0, kBackground);
        });
    }

}  // namespace BECore::Tests
