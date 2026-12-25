#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Render3D/Vertex3D.h>
#include <CoreVulkan/Gpu/VulkanGpuBuffer.h>
#include <CoreVulkan/Gpu/VulkanGpuDepthTexture.h>
#include <CoreVulkan/Gpu/VulkanGpuPipeline.h>
#include <CoreVulkan/Gpu/VulkanGpuResources.h>
#include <CoreVulkan/Gpu/VulkanShaderTable.h>
#include <CoreVulkan/VulkanOffscreenOutput.h>
#include <CoreVulkan/VulkanTexturePipeline.h>
#include <Vulkan/VulkanTestSupport.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kBackBufferSize = 32;
        constexpr uint32_t kDepthWidth = 24;
        constexpr uint32_t kDepthHeight = 16;

        VulkanGpuResources::Setup SetupFor(VulkanRendererBackend& backend) {
            return {&backend.GetVulkanDevice(), backend.GetCommandPool(), VulkanOffscreenOutput::kFormat, &backend.GetTexturePipeline(), VulkanRendererBackend::kMaxFramesInFlight};
        }

        /// ForEachOffscreenBackend() with the GPU objects' owner on it, destroyed after @p body
        void ForEachGpuResources(FunctionRef<void(VulkanGpuResources& resources)> body) {
            ForEachOffscreenBackend(kBackBufferSize, kBackBufferSize, [&body](VulkanRendererBackend& backend) {
                VulkanGpuResources resources;
                ASSERT_TRUE(resources.Initialize(SetupFor(backend)));
                body(resources);
                resources.Destroy();
            });
        }

        IntrusivePtr<IGpuBuffer> MakeBuffer(VulkanGpuResources& resources, BufferUsage usage, uint32_t size, Span<const std::byte> initial) {
            BufferDesc desc;
            desc.usage = usage;
            desc.size = size;
            return resources.CreateBuffer(desc, initial);
        }

        /// One resource of each kind
        struct OneOfEach {
            IntrusivePtr<IGpuBuffer> buffer;
            IntrusivePtr<IGpuDepthTexture> depth;
            IntrusivePtr<IGpuPipeline> pipeline;

            const VulkanGpuBuffer& Buffer() const {
                return static_cast<const VulkanGpuBuffer&>(*buffer);
            }
            const VulkanGpuDepthTexture& Depth() const {
                return static_cast<const VulkanGpuDepthTexture&>(*depth);
            }
            const VulkanGpuPipeline& Pipeline() const {
                return static_cast<const VulkanGpuPipeline&>(*pipeline);
            }
        };

        OneOfEach MakeOneOfEach(VulkanGpuResources& resources) {
            OneOfEach made;
            made.buffer = MakeBuffer(resources, BufferUsage::Vertex, sizeof(Vertex3D), {});
            made.depth = resources.CreateDepthTexture(kDepthWidth, kDepthHeight);
            if (std::expected<IntrusivePtr<IGpuPipeline>, String> pipeline = resources.CreatePipeline(Renderer3D::MakeLitPipelineDesc())) {
                made.pipeline = std::move(*pipeline);
            }
            EXPECT_TRUE(made.buffer && made.depth && made.pipeline);
            return made;
        }

        void ExpectPipeline(VulkanGpuResources& resources, const PipelineDesc& desc, uint32_t textureSlots = 1) {
            const std::expected<IntrusivePtr<IGpuPipeline>, String> made = resources.CreatePipeline(desc);
            ASSERT_TRUE(made.has_value()) << made.error().c_str();
            const VulkanGpuPipeline& pipeline = static_cast<const VulkanGpuPipeline&>(**made);
            EXPECT_NE(pipeline.GetVkPipeline(), VkPipeline{VK_NULL_HANDLE});
            EXPECT_NE(pipeline.GetLayout(), VkPipelineLayout{VK_NULL_HANDLE});
            EXPECT_EQ(pipeline.GetTextureSlotCount(), textureSlots);
        }

        void ExpectDepthOnlyPipeline(VulkanGpuResources& resources, const PipelineDesc& desc) {
            const std::expected<IntrusivePtr<IGpuPipeline>, String> made = resources.CreatePipeline(desc);
            ASSERT_TRUE(made.has_value()) << made.error().c_str();
            const VulkanGpuPipeline& pipeline = static_cast<const VulkanGpuPipeline&>(**made);
            EXPECT_NE(pipeline.GetVkPipeline(), VkPipeline{VK_NULL_HANDLE});
            EXPECT_EQ(pipeline.GetTextureSlotCount(), 0u);
        }

        void ExpectRefusal(VulkanGpuResources& resources, const PipelineDesc& desc, StringView reason) {
            const std::expected<IntrusivePtr<IGpuPipeline>, String> made = resources.CreatePipeline(desc);
            ASSERT_FALSE(made.has_value()) << "expected a refusal that says: " << reason.data();
            EXPECT_NE(made.error().find(reason.data()), String::npos) << made.error().c_str();
        }

    }  // namespace

    TEST(VulkanGpuResourceTest, VertexAndIndexBuffersOfBothTypesAreMade) {
        ForEachGpuResources([](VulkanGpuResources& resources) {
            const Array<Vertex3D, 3> vertices{};
            const Array<uint16_t, 3> shortIndices{0, 1, 2};
            const Array<uint32_t, 3> longIndices{0, 1, 2};
            const auto bytes = [](const auto& values) { return Span<const std::byte>{reinterpret_cast<const std::byte*>(values.data()), sizeof(values)}; };

            const IntrusivePtr<IGpuBuffer> vertex = MakeBuffer(resources, BufferUsage::Vertex, sizeof(vertices), bytes(vertices));
            const IntrusivePtr<IGpuBuffer> shorts = MakeBuffer(resources, BufferUsage::Index, sizeof(shortIndices), bytes(shortIndices));
            // Room to spare behind the initial data, and no initial data at all
            const IntrusivePtr<IGpuBuffer> longs = MakeBuffer(resources, BufferUsage::Index, 4 * sizeof(longIndices), bytes(longIndices));
            const IntrusivePtr<IGpuBuffer> empty = MakeBuffer(resources, BufferUsage::Vertex, sizeof(vertices), {});

            for (const IntrusivePtr<IGpuBuffer>& buffer : {vertex, shorts, longs, empty}) {
                ASSERT_TRUE(buffer);
                EXPECT_NE(static_cast<const VulkanGpuBuffer&>(*buffer).GetVkBuffer(), VkBuffer{VK_NULL_HANDLE});
            }
            EXPECT_EQ(longs->GetDesc().size, 4 * sizeof(longIndices));
            EXPECT_EQ(longs->GetDesc().usage, BufferUsage::Index);
        });
    }

    TEST(VulkanGpuResourceTest, ABufferWithoutASizeOrWithMoreDataThanItHoldsIsEmpty) {
        ForEachGpuResources([](VulkanGpuResources& resources) {
            const Array<std::byte, 8> data{};
            EXPECT_FALSE(MakeBuffer(resources, BufferUsage::Vertex, 0, {}));
            EXPECT_FALSE(MakeBuffer(resources, BufferUsage::Vertex, 4, {data.data(), data.size()}));
        });
    }

    TEST(VulkanGpuResourceTest, ADepthTextureHasTheSizeAskedForAndAnImpossibleSizeIsEmpty) {
        ForEachGpuResources([](VulkanGpuResources& resources) {
            const IntrusivePtr<IGpuDepthTexture> depth = resources.CreateDepthTexture(kDepthWidth, kDepthHeight);
            ASSERT_TRUE(depth);
            EXPECT_EQ(depth->GetWidth(), kDepthWidth);
            EXPECT_EQ(depth->GetHeight(), kDepthHeight);
            EXPECT_EQ(depth->GetFormat(), DepthFormat::Depth32Float);
            EXPECT_NE(static_cast<const VulkanGpuDepthTexture&>(*depth).GetImageView(), VkImageView{VK_NULL_HANDLE});

            constexpr uint32_t kBeyondAnyDevice = 1u << 30;
            EXPECT_FALSE(resources.CreateDepthTexture(0, kDepthHeight));
            EXPECT_FALSE(resources.CreateDepthTexture(kDepthWidth, 0));
            EXPECT_FALSE(resources.CreateDepthTexture(kBeyondAnyDevice, kDepthHeight));
        });
    }

    TEST(VulkanGpuResourceTest, APipelineNeedsASetPerTextureSlotBesideTheFrameSet) {
        EXPECT_TRUE(VulkanTextureSlotsFit(0, kVulkanGuaranteedBoundSets));
        EXPECT_TRUE(VulkanTextureSlotsFit(kVulkanGuaranteedBoundSets - 1, kVulkanGuaranteedBoundSets));
        EXPECT_FALSE(VulkanTextureSlotsFit(kVulkanGuaranteedBoundSets, kVulkanGuaranteedBoundSets));
        EXPECT_TRUE(VulkanTextureSlotsFit(kVulkanMaxTextureSlots, kVulkanMaxTextureSlots + 1));
        EXPECT_FALSE(VulkanTextureSlotsFit(kVulkanMaxTextureSlots, kVulkanMaxTextureSlots));
        // The shadowed surface shaders have seven (the environment's map is the last), so they need eight bound sets
        EXPECT_TRUE(VulkanTextureSlotsFit(7, 8));
        EXPECT_FALSE(VulkanTextureSlotsFit(7, 7));
        // A screen texture is an eighth slot and no set of its own
        EXPECT_TRUE(VulkanTextureSlotsFit(ShaderInterface{.textureSlots = 8, .screenTexture = true}.NumberedTextureSlots(), 8));
    }

    TEST(VulkanGpuResourceTest, PipelinesOfEveryBlendCullAndDepthStateAreMade) {
        ForEachGpuResources([](VulkanGpuResources& resources) {
            for (const BlendMode blend : {BlendMode::Alpha, BlendMode::Add, BlendMode::Multiply}) {
                PipelineDesc desc = Renderer3D::MakeLitPipelineDesc();
                desc.blend = blend;
                ExpectPipeline(resources, desc);
            }

            PipelineDesc flat = Renderer3D::MakeLitPipelineDesc();
            flat.depthTest = false;
            flat.depthWrite = false;
            flat.depthFormat = DepthFormat::None;
            flat.cullMode = CullMode::None;
            ExpectPipeline(resources, flat);

            PipelineDesc writeOnly = Renderer3D::MakeLitPipelineDesc();
            writeOnly.depthTest = false;
            writeOnly.cullMode = CullMode::Front;
            ExpectPipeline(resources, writeOnly);
        });
    }

    TEST(VulkanGpuResourceTest, TheShadowedLitPipelineReadsTwoTextureSlots) {
        ForEachGpuResources([](VulkanGpuResources& resources) {
            const std::expected<IntrusivePtr<IGpuPipeline>, String> made = resources.CreatePipeline(Renderer3D::MakeShadowedLitPipelineDesc());
            ASSERT_TRUE(made.has_value()) << made.error().c_str();
            EXPECT_EQ(static_cast<const VulkanGpuPipeline&>(**made).GetTextureSlotCount(), 2u);
        });
    }

    TEST(VulkanGpuResourceTest, ADepthOnlyPipelineTakesAShaderWithOrWithoutAFragmentStage) {
        ForEachGpuResources([](VulkanGpuResources& resources) {
            ExpectDepthOnlyPipeline(resources, Renderer3D::MakeShadowDepthPipelineDesc());
            PipelineDesc untested = Renderer3D::MakeShadowDepthPipelineDesc();
            untested.depthTest = false;
            untested.cullMode = CullMode::None;
            ExpectDepthOnlyPipeline(resources, untested);

            PipelineDesc withColor = Renderer3D::MakeShadowDepthPipelineDesc();
            withColor.colorAttachment = true;
            ExpectRefusal(resources, withColor, "no fragment stage");

            // The alpha test: a fragment stage that reads a texture and writes no colour
            const PipelineDesc cutout = Renderer3D::MakeInstancedCutoutShadowDepthPipelineDesc();
            const std::expected<IntrusivePtr<IGpuPipeline>, String> made = resources.CreatePipeline(cutout);
            EXPECT_TRUE(made.has_value()) << (made ? "" : made.error().c_str());
        });
    }

    TEST(VulkanGpuResourceTest, PipelinesWithAnInstanceLayoutAreMade) {
        ForEachGpuResources([](VulkanGpuResources& resources) {
            // Attributes the shader does not read
            PipelineDesc unread = Renderer3D::MakeLitPipelineDesc();
            unread.instanceLayout.stride = 2 * VertexFormatSize(VertexFormat::Float4);
            unread.instanceLayout.AddAttribute(kVertex3DUvLocation + 1, VertexFormat::Float4, 0);
            unread.instanceLayout.AddAttribute(kVertex3DUvLocation + 2, VertexFormat::Float4, VertexFormatSize(VertexFormat::Float4));
            ExpectPipeline(resources, unread);

            // An input the shader reads, taken once per instance
            PipelineDesc read = Renderer3D::MakeLitPipelineDesc();
            read.vertexLayout = {};
            read.vertexLayout.stride = sizeof(Vertex3D);
            read.vertexLayout.AddAttribute(kVertex3DPositionLocation, VertexFormat::Float3, offsetof(Vertex3D, position));
            read.vertexLayout.AddAttribute(kVertex3DNormalLocation, VertexFormat::Float3, offsetof(Vertex3D, normal));
            read.instanceLayout.stride = VertexFormatSize(VertexFormat::Float2);
            read.instanceLayout.AddAttribute(kVertex3DUvLocation, VertexFormat::Float2, 0);
            ExpectPipeline(resources, read);

            // The colour texture, the environment's and the ambient occlusion's
            ExpectPipeline(resources, Renderer3D::MakeInstancedLitPipelineDesc(), 3);
            const std::expected<IntrusivePtr<IGpuPipeline>, String> shadowed = resources.CreatePipeline(Renderer3D::MakeInstancedShadowedLitPipelineDesc());
            EXPECT_TRUE(shadowed.has_value()) << shadowed.error().c_str();
            ExpectDepthOnlyPipeline(resources, Renderer3D::MakeInstancedShadowDepthPipelineDesc());
            ExpectDepthOnlyPipeline(resources, Renderer3D::MakeInstancedWindShadowDepthPipelineDesc());
        });
    }

    TEST(VulkanGpuResourceTest, ARefusedPipelineSaysWhy) {
        ForEachGpuResources([](VulkanGpuResources& resources) {
            PipelineDesc unknown = Renderer3D::MakeLitPipelineDesc();
            unknown.shader = "NoSuchShader"_intern;
            ExpectRefusal(resources, unknown, "no such shader");

            PipelineDesc frame = Renderer3D::MakeLitPipelineDesc();
            frame.frameConstantsSize -= kConstantsAlignment;
            ExpectRefusal(resources, frame, "the shader declares");

            PipelineDesc draw = Renderer3D::MakeLitPipelineDesc();
            draw.drawConstantsSize = 0;
            ExpectRefusal(resources, draw, "the shader declares");

            PipelineDesc noNormal = Renderer3D::MakeLitPipelineDesc();
            noNormal.vertexLayout = {};
            noNormal.vertexLayout.stride = sizeof(Vertex3D);
            noNormal.vertexLayout.AddAttribute(kVertex3DPositionLocation, VertexFormat::Float3, offsetof(Vertex3D, position));
            noNormal.vertexLayout.AddAttribute(kVertex3DUvLocation, VertexFormat::Float2, offsetof(Vertex3D, uv));
            ExpectRefusal(resources, noNormal, "reads location 1");

            // A rule every backend applies (ValidatePipelineDesc)
            PipelineDesc noDepthFormat = Renderer3D::MakeLitPipelineDesc();
            noDepthFormat.depthFormat = DepthFormat::None;
            ExpectRefusal(resources, noDepthFormat, "no depth format");
        });
    }

    TEST(VulkanGpuResourceTest, ARenderPassIsMadeOnceForEachKey) {
        ForEachGpuResources([](VulkanGpuResources& resources) {
            struct ColorUse {
                PassLoadOp loadOp;
                VkImageLayout initialLayout;
            };
            const Array<ColorUse, 3> colors{ColorUse{PassLoadOp::Clear, VK_IMAGE_LAYOUT_UNDEFINED}, ColorUse{PassLoadOp::Load, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL},
                                            ColorUse{PassLoadOp::DontCare, VK_IMAGE_LAYOUT_UNDEFINED}};
            const Array<Optional<PassLoadOp>, 4> depths{Optional<PassLoadOp>{}, PassLoadOp::Clear, PassLoadOp::Load, PassLoadOp::DontCare};

            Vector<VkRenderPass> made;
            for (const ColorUse& color : colors) {
                for (const Optional<PassLoadOp>& depth : depths) {
                    for (const VkImageLayout finalLayout : {VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}) {
                        const VulkanGpuPassKey key{VulkanOffscreenOutput::kFormat, color.loadOp, color.initialLayout, finalLayout, depth};
                        const VkRenderPass pass = resources.GetRenderPasses().Get(key);
                        ASSERT_NE(pass, VkRenderPass{VK_NULL_HANDLE});
                        EXPECT_EQ(resources.GetRenderPasses().Get(key), pass);
                        for (const VkRenderPass other : made) {
                            EXPECT_NE(pass, other);
                        }
                        made.push_back(pass);
                    }
                }
            }
            for (const PassLoadOp depth : {PassLoadOp::Clear, PassLoadOp::Load, PassLoadOp::DontCare}) {
                VulkanGpuPassKey key;
                key.depthLoadOp = depth;
                const VkRenderPass pass = resources.GetRenderPasses().Get(key);
                ASSERT_NE(pass, VkRenderPass{VK_NULL_HANDLE});
                EXPECT_EQ(resources.GetRenderPasses().Get(key), pass);
                for (const VkRenderPass other : made) {
                    EXPECT_NE(pass, other);
                }
                made.push_back(pass);
            }
        });
    }

    TEST(VulkanGpuResourceTest, AReleasedObjectWaitsForTheNextFrameOfTheNewestSlot) {
        ForEachGpuResources([](VulkanGpuResources& resources) {
            const VulkanRetireQueue& queue = resources.GetRetireQueue();
            resources.BeginFrame(0);
            OneOfEach made = MakeOneOfEach(resources);
            resources.BeginFrame(1);
            made = {};
            EXPECT_EQ(queue.GetPendingCount(), 3u);
            // The frame of slot 1 may use them; the next one of slot 0 does not prove that it has finished
            resources.BeginFrame(0);
            EXPECT_EQ(queue.GetPendingCount(), 3u);
            resources.BeginFrame(1);
            EXPECT_EQ(queue.GetPendingCount(), 0u);
        });
    }

    TEST(VulkanGpuResourceTest, AnOwnerMadeInTheMiddleOfAFrameKeepsWhatIsReleasedForThatFrame) {
        ForEachOffscreenBackend(kBackBufferSize, kBackBufferSize, [](VulkanRendererBackend& backend) {
            VulkanGpuResources::Setup setup = SetupFor(backend);
            setup.frameSlot = 1;
            VulkanGpuResources resources;
            ASSERT_TRUE(resources.Initialize(setup));
            MakeOneOfEach(resources);
            resources.BeginFrame(0);
            EXPECT_EQ(resources.GetRetireQueue().GetPendingCount(), 3u);
            resources.BeginFrame(1);
            EXPECT_EQ(resources.GetRetireQueue().GetPendingCount(), 0u);
        });
    }

    // The validation layer of the ctest entry reports an object that the device still has when it is destroyed
    TEST(VulkanGpuResourceTest, ResourcesReleasedInAnyOrderLeaveNothingBehind) {
        ForEachGpuResources([](VulkanGpuResources& resources) {
            OneOfEach first = MakeOneOfEach(resources);
            OneOfEach second = MakeOneOfEach(resources);
            first.buffer = {};
            second.pipeline = {};
            first.depth = {};
            second.buffer = {};
            first.pipeline = {};
            EXPECT_NE(second.Depth().GetImageView(), VkImageView{VK_NULL_HANDLE});
            second.depth = {};
            EXPECT_EQ(resources.GetRetireQueue().GetPendingCount(), 6u);
        });
    }

    TEST(VulkanGpuResourceTest, ADepthTextureHasASetThatIsFreedWithIt) {
        ForEachGpuResources([](VulkanGpuResources& resources) {
            constexpr uint32_t kTextures = VulkanTexturePipeline::kSetsPerPool + 1;
            uint32_t slot = 0;
            for (int frame = 0; frame < 2 * VulkanRendererBackend::kMaxFramesInFlight; ++frame) {
                resources.BeginFrame(slot);
                Vector<IntrusivePtr<IGpuDepthTexture>> textures;
                for (uint32_t i = 0; i < kTextures; ++i) {
                    textures.push_back(resources.CreateDepthTexture(kDepthWidth, kDepthHeight));
                    ASSERT_TRUE(textures.back());
                    EXPECT_NE(static_cast<const VulkanGpuDepthTexture&>(*textures.back()).GetDescriptorSet(), VkDescriptorSet{VK_NULL_HANDLE});
                }
                slot = (slot + 1) % VulkanRendererBackend::kMaxFramesInFlight;
            }
        });
    }

    TEST(VulkanGpuResourceTest, AResourceThatOutlivesItsOwnerAndTheDeviceIsHarmless) {
        ForEachAdapter([](uint32_t adapter) {
            const IntrusivePtr<VulkanRendererBackend> backend = New<VulkanRendererBackend>();
            ASSERT_TRUE(backend->InitializeOffscreen(kBackBufferSize, kBackBufferSize, adapter).has_value());
            VulkanGpuResources resources;
            ASSERT_TRUE(resources.Initialize(SetupFor(*backend)));
            OneOfEach made = MakeOneOfEach(resources);

            resources.Destroy();
            EXPECT_EQ(made.Buffer().GetVkBuffer(), VkBuffer{VK_NULL_HANDLE});
            EXPECT_EQ(made.Depth().GetImageView(), VkImageView{VK_NULL_HANDLE});
            EXPECT_EQ(made.Pipeline().GetVkPipeline(), VkPipeline{VK_NULL_HANDLE});
            EXPECT_EQ(made.depth->GetWidth(), kDepthWidth);
            EXPECT_FALSE(MakeBuffer(resources, BufferUsage::Vertex, sizeof(Vertex3D), {}));
            EXPECT_FALSE(resources.CreateDepthTexture(kDepthWidth, kDepthHeight));
            EXPECT_FALSE(resources.CreatePipeline(Renderer3D::MakeLitPipelineDesc()).has_value());

            backend->Destroy();
            made = {};
        });
    }

}  // namespace BECore::Tests
