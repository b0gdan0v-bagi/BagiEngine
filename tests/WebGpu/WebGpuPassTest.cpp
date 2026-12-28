#include <Common/GpuPassCases.h>
#include <WebGpu/WebGpuTestSupport.h>

// What the WebGPU backend alone has of the passes of IGpuDevice; the shared cases are in Common/GpuCases/PassTest.cpp

namespace BECore::Tests {

    using namespace GpuPass;

    // The other half of the WebGL case, a vertex offset that reaches before the buffer, is GL's alone: WebGPU's draw takes a signed one
    TEST(WebGpuPassTest, ABoundBufferOutlivesItsOwner) {
        WithWebGpuBackend(kWidth, kHeight, [](WebGpuRendererBackend& backend) {
            const Painter painter(backend, false);
            ASSERT_TRUE(painter.device);

            const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
                painter.device->BeginPass(LoadingPass(nullptr));
                painter.Bind(kOrange);
                {
                    const IntrusivePtr<Mesh> leftHalf = painter.Quad(-1.0f, -1.0f, 0.0f, 1.0f);
                    ASSERT_TRUE(leftHalf);
                    painter.device->SetVertexBuffer(leftHalf->GetVertexBuffer());
                    painter.device->SetIndexBuffer(leftHalf->GetIndexBuffer(), Mesh::GetIndexType());
                }
                painter.device->DrawIndexed(kQuadIndexCount, 0, 0);
                painter.device->EndPass();
            });
            ExpectPixel(image, 16, 24, kOrange);
            ExpectPixel(image, 48, 24, kBackground);
        });
    }

}  // namespace BECore::Tests
