#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <Common/GpuSingleDraw.h>
#include <WebGpu/WebGpuTestSupport.h>

// The rules of the IRenderer and IGpuDevice contract that the WebGPU API would hold otherwise

namespace BECore::Tests {

    TEST(WebGpuContractTest, AnAttributeTheShaderDoesNotDeclareIsNotGivenToTheDevice) {
        // Past the attributes a WebGPU device has by default
        constexpr uint32_t kLocationBeyondTheDevice = 30;
        WithWebGpuBackend(16, 16, [](WebGpuRendererBackend& backend) {
            PipelineDesc desc = GpuSingleDraw::MakeSingleLitPipelineDesc();
            ASSERT_TRUE(desc.vertexLayout.AddAttribute(kLocationBeyondTheDevice, VertexFormat::Float3, 0));
            EXPECT_TRUE(backend.GetGpuDevice()->CreatePipeline(desc).has_value());
        });
    }

}  // namespace BECore::Tests
