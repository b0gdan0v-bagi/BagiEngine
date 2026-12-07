#include <BECore/Renderer/MipChain.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Render3D/Vertex3D.h>
#include <SdlGpu/SdlGpuTestSupport.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kBackBufferSize = 32;
        constexpr uint32_t kDepthWidth = 24;
        constexpr uint32_t kDepthHeight = 16;
        constexpr uint32_t kBeyondAnyDevice = 1u << 30;

        /// ForEachSdlGpuBackend() with the GPU device of the backend
        void ForEachSdlGpuDevice(FunctionRef<void(SdlGpuRendererBackend& backend, IGpuDevice& device)> body) {
            ForEachSdlGpuBackend(kBackBufferSize, kBackBufferSize, [&body](SdlGpuRendererBackend& backend, SdlGpuDriver) {
                IGpuDevice* device = backend.GetGpuDevice();
                ASSERT_NE(device, nullptr) << backend.GetNoGpuDeviceReason().c_str();
                body(backend, *device);
            });
        }

        IntrusivePtr<IGpuBuffer> MakeBuffer(IGpuDevice& device, BufferUsage usage, uint32_t size, Span<const std::byte> initial) {
            BufferDesc desc;
            desc.usage = usage;
            desc.size = size;
            return device.CreateBuffer(desc, initial);
        }

        void ExpectPipeline(IGpuDevice& device, const PipelineDesc& desc) {
            const std::expected<IntrusivePtr<IGpuPipeline>, String> made = device.CreatePipeline(desc);
            EXPECT_TRUE(made.has_value()) << made.error().c_str();
        }

        void ExpectRefusal(IGpuDevice& device, const PipelineDesc& desc, StringView reason) {
            const std::expected<IntrusivePtr<IGpuPipeline>, String> made = device.CreatePipeline(desc);
            ASSERT_FALSE(made.has_value()) << "expected a refusal that says: " << reason.data();
            EXPECT_NE(made.error().find(reason.data()), String::npos) << made.error().c_str();
        }

    }  // namespace

    // Metal's validation layer ends the process on a copy whose size it does not take
    TEST(SdlGpuResourceTest, VertexAndIndexBuffersOfAnySizeAreMade) {
        ForEachSdlGpuDevice([](SdlGpuRendererBackend&, IGpuDevice& device) {
            const Array<Vertex3D, 3> vertices{};
            const Array<uint16_t, 3> shortIndices{0, 1, 2};
            const auto bytes = [](const auto& values) { return Span<const std::byte>{reinterpret_cast<const std::byte*>(values.data()), sizeof(values)}; };

            const IntrusivePtr<IGpuBuffer> vertex = MakeBuffer(device, BufferUsage::Vertex, sizeof(vertices), bytes(vertices));
            const IntrusivePtr<IGpuBuffer> shorts = MakeBuffer(device, BufferUsage::Index, sizeof(shortIndices), bytes(shortIndices));
            // Room to spare behind the initial data, and no initial data at all
            const IntrusivePtr<IGpuBuffer> roomy = MakeBuffer(device, BufferUsage::Index, 7 * sizeof(shortIndices), bytes(shortIndices));
            const IntrusivePtr<IGpuBuffer> blank = MakeBuffer(device, BufferUsage::Vertex, sizeof(vertices), {});

            ASSERT_TRUE(vertex && shorts && roomy && blank);
            EXPECT_EQ(shorts->GetDesc().size, sizeof(shortIndices));
            EXPECT_EQ(roomy->GetDesc().size, 7 * sizeof(shortIndices));
            EXPECT_EQ(roomy->GetDesc().usage, BufferUsage::Index);

            const Array<std::byte, 8> data{};
            EXPECT_FALSE(MakeBuffer(device, BufferUsage::Vertex, 0, {}));
            EXPECT_FALSE(MakeBuffer(device, BufferUsage::Vertex, 4, {data.data(), data.size()}));
        });
    }

    // SDL would end the process on a size the device cannot make, so the backend must not ask for it
    TEST(SdlGpuResourceTest, ADepthTextureHasTheSizeAskedForAndAnImpossibleSizeIsEmpty) {
        ForEachSdlGpuDevice([](SdlGpuRendererBackend&, IGpuDevice& device) {
            const IntrusivePtr<IGpuDepthTexture> depth = device.CreateDepthTexture(kDepthWidth, kDepthHeight);
            ASSERT_TRUE(depth);
            EXPECT_EQ(depth->GetWidth(), kDepthWidth);
            EXPECT_EQ(depth->GetHeight(), kDepthHeight);
            EXPECT_EQ(depth->GetFormat(), DepthFormat::Depth32Float);
            EXPECT_FALSE(device.CreateDepthTexture(0, kDepthHeight));
            EXPECT_FALSE(device.CreateDepthTexture(kDepthWidth, 0));
            EXPECT_FALSE(device.CreateDepthTexture(kBeyondAnyDevice, kDepthHeight));
        });
    }

    TEST(SdlGpuResourceTest, ATextureGetsItsMipLevelsAndCountsThem) {
        ForEachSdlGpuDevice([](SdlGpuRendererBackend& backend, IGpuDevice&) {
            constexpr uint32_t kWidth = 6;
            constexpr uint32_t kHeight = 4;
            const Array<uint8_t, kWidth * kHeight * 4> pixels{};
            backend.TakeRenderCounters();
            const IntrusivePtr<ITexture> full = backend.CreateTexture(pixels.data(), kWidth, kHeight);
            ASSERT_TRUE(full);
            EXPECT_EQ(full->GetMipLevelCount(), 3u);
            EXPECT_EQ(backend.TakeRenderCounters().textureUploadBytes, MipChain::ChainBytes(kWidth, kHeight, 3));
            const IntrusivePtr<ITexture> flat = backend.CreateTexture(pixels.data(), kWidth, kHeight, TextureMips::None());
            ASSERT_TRUE(flat);
            EXPECT_EQ(flat->GetMipLevelCount(), 1u);
            EXPECT_FALSE(backend.CreateTexture(pixels.data(), 0, kHeight));
            EXPECT_FALSE(backend.CreateTexture(pixels.data(), kBeyondAnyDevice, 1));
        });
    }

    // SDL's debug mode ends the process on a pipeline the driver does not take
    TEST(SdlGpuResourceTest, PipelinesOfEveryBlendCullAndDepthStateAreMade) {
        ForEachSdlGpuDevice([](SdlGpuRendererBackend&, IGpuDevice& device) {
            for (const BlendMode blend : {BlendMode::Alpha, BlendMode::Add, BlendMode::Multiply}) {
                PipelineDesc desc = Renderer3D::MakeLitPipelineDesc();
                desc.blend = blend;
                ExpectPipeline(device, desc);
            }

            PipelineDesc flat = Renderer3D::MakeLitPipelineDesc();
            flat.depthTest = false;
            flat.depthWrite = false;
            flat.depthFormat = DepthFormat::None;
            flat.cullMode = CullMode::None;
            ExpectPipeline(device, flat);

            PipelineDesc writeOnly = Renderer3D::MakeLitPipelineDesc();
            writeOnly.depthTest = false;
            writeOnly.cullMode = CullMode::Front;
            ExpectPipeline(device, writeOnly);

            ExpectPipeline(device, Renderer3D::MakeShadowedLitPipelineDesc());

            ExpectPipeline(device, Renderer3D::MakeShadowDepthPipelineDesc());
            PipelineDesc untested = Renderer3D::MakeShadowDepthPipelineDesc();
            untested.depthTest = false;
            untested.cullMode = CullMode::None;
            ExpectPipeline(device, untested);
        });
    }

    TEST(SdlGpuResourceTest, PipelinesWithAnInstanceLayoutAreMade) {
        ForEachSdlGpuDevice([](SdlGpuRendererBackend&, IGpuDevice& device) {
            // Attributes the shader does not read
            PipelineDesc unread = Renderer3D::MakeLitPipelineDesc();
            unread.instanceLayout.stride = 2 * VertexFormatSize(VertexFormat::Float4);
            unread.instanceLayout.AddAttribute(kVertex3DUvLocation + 1, VertexFormat::Float4, 0);
            unread.instanceLayout.AddAttribute(kVertex3DUvLocation + 2, VertexFormat::Float4, VertexFormatSize(VertexFormat::Float4));
            ExpectPipeline(device, unread);

            // An input the shader reads, taken once per instance
            PipelineDesc read = Renderer3D::MakeLitPipelineDesc();
            read.vertexLayout = {};
            read.vertexLayout.stride = sizeof(Vertex3D);
            read.vertexLayout.AddAttribute(kVertex3DPositionLocation, VertexFormat::Float3, offsetof(Vertex3D, position));
            read.vertexLayout.AddAttribute(kVertex3DNormalLocation, VertexFormat::Float3, offsetof(Vertex3D, normal));
            read.instanceLayout.stride = VertexFormatSize(VertexFormat::Float2);
            read.instanceLayout.AddAttribute(kVertex3DUvLocation, VertexFormat::Float2, 0);
            ExpectPipeline(device, read);

            ExpectPipeline(device, Renderer3D::MakeInstancedLitPipelineDesc());
            ExpectPipeline(device, Renderer3D::MakeInstancedShadowedLitPipelineDesc());
            ExpectPipeline(device, Renderer3D::MakeInstancedShadowDepthPipelineDesc());
        });
    }

    TEST(SdlGpuResourceTest, ARefusedPipelineSaysWhy) {
        ForEachSdlGpuDevice([](SdlGpuRendererBackend&, IGpuDevice& device) {
            PipelineDesc unknown = Renderer3D::MakeLitPipelineDesc();
            unknown.shader = "NoSuchShader"_intern;
            ExpectRefusal(device, unknown, "no such shader");

            PipelineDesc frame = Renderer3D::MakeLitPipelineDesc();
            frame.frameConstantsSize -= kConstantsAlignment;
            ExpectRefusal(device, frame, "the shader declares");

            PipelineDesc noNormal = Renderer3D::MakeLitPipelineDesc();
            noNormal.vertexLayout = {};
            noNormal.vertexLayout.stride = sizeof(Vertex3D);
            noNormal.vertexLayout.AddAttribute(kVertex3DPositionLocation, VertexFormat::Float3, offsetof(Vertex3D, position));
            noNormal.vertexLayout.AddAttribute(kVertex3DUvLocation, VertexFormat::Float2, offsetof(Vertex3D, uv));
            ExpectRefusal(device, noNormal, "reads location 1");

            PipelineDesc withColor = Renderer3D::MakeShadowDepthPipelineDesc();
            withColor.colorAttachment = true;
            ExpectRefusal(device, withColor, "no fragment stage");

            // A rule every backend applies (ValidatePipelineDesc)
            PipelineDesc noDepthFormat = Renderer3D::MakeLitPipelineDesc();
            noDepthFormat.depthFormat = DepthFormat::None;
            ExpectRefusal(device, noDepthFormat, "no depth format");

            // Metal's rule, which would end the process
            PipelineDesc oddStride = Renderer3D::MakeLitPipelineDesc();
            oddStride.vertexLayout.stride += 2;
            ExpectRefusal(device, oddStride, "multiples of 4");
            PipelineDesc oddInstanceStride = Renderer3D::MakeLitPipelineDesc();
            oddInstanceStride.instanceLayout.stride = VertexFormatSize(VertexFormat::Float2) + 2;
            ExpectRefusal(device, oddInstanceStride, "the instance layout must be multiples of 4");
        });
    }

}  // namespace BECore::Tests
