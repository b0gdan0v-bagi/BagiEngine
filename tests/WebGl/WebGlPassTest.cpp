#include <Common/GpuPassCases.h>
#include <WebGl/WebGlTestSupport.h>

// What the WebGL backend alone has of the passes of IGpuDevice; the shared cases are in Common/GpuCases/PassTest.cpp

namespace BECore::Tests {

    using namespace GpuPass;

    // WebGL's own rules: no vertex offset at a draw, and a deleted buffer is no buffer even while a draw has it bound
    TEST(WebGlPassTest, ABoundBufferOutlivesItsOwnerAndAnOffsetBeforeTheVerticesIsDropped) {
        WithWebGlBackend(kWidth, kHeight, [](WebGlRendererBackend& backend) {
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
                const DrawConstants green{Mat4::Identity(), ColorToLinear(kGreen)};
                painter.device->SetConstants(ConstantsSlot::Draw, BytesOf(green));
                painter.device->DrawIndexed(kQuadIndexCount, 0, -4);
                painter.device->EndPass();
            });
            ExpectPixel(image, 16, 24, kOrange);
            ExpectPixel(image, 48, 24, kBackground);
        });
    }

}  // namespace BECore::Tests
