#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <Common/GpuSingleDraw.h>
#include <SdlGpu/SdlGpuTestSupport.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kBackBufferSize = 32;

        void ExpectRefusal(IGpuDevice& device, const PipelineDesc& desc, StringView reason) {
            const std::expected<IntrusivePtr<IGpuPipeline>, String> made = device.CreatePipeline(desc);
            ASSERT_FALSE(made.has_value()) << "expected a refusal that says: " << reason.data();
            EXPECT_NE(made.error().find(reason.data()), String::npos) << made.error().c_str();
        }

    }  // namespace

    TEST(SdlGpuResourceTest, APipelineWithAStrideThatIsNoMultipleOfFourIsRefused) {
        ForEachSdlGpuBackend(kBackBufferSize, kBackBufferSize, [](SdlGpuRendererBackend& backend, SdlGpuDriver) {
            IGpuDevice* device = backend.GetGpuDevice();
            ASSERT_NE(device, nullptr) << backend.GetNoGpuDeviceReason().c_str();

            // Metal's rule, which would end the process
            PipelineDesc oddStride = GpuSingleDraw::MakeSingleLitPipelineDesc();
            oddStride.vertexLayout.stride += 2;
            ExpectRefusal(*device, oddStride, "multiples of 4");
            PipelineDesc oddInstanceStride = GpuSingleDraw::MakeSingleLitPipelineDesc();
            oddInstanceStride.instanceLayout.stride = VertexFormatSize(VertexFormat::Float2) + 2;
            ExpectRefusal(*device, oddInstanceStride, "the instance layout must be multiples of 4");
        });
    }

}  // namespace BECore::Tests
