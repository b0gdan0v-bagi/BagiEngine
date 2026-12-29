#include <Common/GpuPassCases.h>
#include <Common/GpuSingleDraw.h>
#include <WebGl/WebGlTestSupport.h>

// What the WebGL backend alone has of the passes of IGpuDevice; the shared cases are in Common/GpuCases/PassTest.cpp

namespace BECore::Tests {

    using namespace GpuPass;

    // WebGL's own rule, since a draw there takes no vertex offset
    TEST(WebGlPassTest, AnOffsetBeforeTheVerticesIsDropped) {
        WithWebGlBackend(kWidth, kHeight, [](WebGlRendererBackend& backend) {
            const Painter painter(backend, false);
            ASSERT_TRUE(painter.device);
            const IntrusivePtr<Mesh> leftHalf = painter.Quad(-1.0f, -1.0f, 0.0f, 1.0f);
            ASSERT_TRUE(leftHalf);

            const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
                painter.device->BeginPass(LoadingPass(nullptr));
                painter.Bind(kOrange);
                painter.device->SetVertexBuffer(leftHalf->GetVertexBuffer());
                painter.device->SetIndexBuffer(leftHalf->GetIndexBuffer(), Mesh::GetIndexType());
                painter.device->DrawIndexed(kQuadIndexCount, 0, 0);
                const GpuSingleDraw::SingleDrawConstants green{Mat4::Identity(), ColorToLinear(kGreen)};
                painter.device->SetConstants(ConstantsSlot::Draw, BytesOf(green));
                painter.device->DrawIndexed(kQuadIndexCount, 0, -4);
                painter.device->EndPass();
            });
            ExpectPixel(image, 16, 24, kOrange);
            ExpectPixel(image, 48, 24, kBackground);
        });
    }

}  // namespace BECore::Tests
