#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/BlockImage.h>
#include <BECore/Renderer/Gpu/GpuPainter2D.h>
#include <BECore/Renderer/Gpu/GpuValidation.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/Render3D/AmbientOcclusionPass.h>
#include <BECore/Renderer/Render3D/BloomChain.h>
#include <BECore/Renderer/Render3D/DecalPass.h>
#include <BECore/Renderer/Render3D/DepthOfFieldChain.h>
#include <BECore/Renderer/Render3D/LdrChain.h>
#include <BECore/Renderer/Render3D/MotionBlurChain.h>
#include <BECore/Renderer/Render3D/MotionPass.h>
#include <BECore/Renderer/Render3D/PostChain.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Render3D/ScreenReflectionPass.h>
#include <BECore/Renderer/Render3D/ScreenReflectionSource.h>
#include <BECore/Renderer/Render3D/ShaderInterface.h>
#include <BECore/Renderer/Render3D/TemporalChain.h>
#include <BECore/Renderer/Render3D/UpscalePass.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <BECore/ShaderTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <CoreSDL/SDLRendererBackend.h>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kFrameBytes = 112;
        constexpr uint32_t kDrawBytes = 80;
        constexpr uint32_t kVertexStride = 32;
        constexpr uint32_t kTargetSize = 256;
        constexpr uint32_t kCubeIndexCount = 36;
        constexpr uint32_t kInstanceStride = 16;
        constexpr float kTolerance = 1e-6f;

        PipelineDesc MakeLitDesc() {
            PipelineDesc desc;
            desc.shader = "Lit3D"_intern;
            desc.vertexLayout.stride = kVertexStride;
            desc.vertexLayout.AddAttribute(0, VertexFormat::Float3, 0);
            desc.vertexLayout.AddAttribute(1, VertexFormat::Float3, 12);
            desc.vertexLayout.AddAttribute(2, VertexFormat::Float2, 24);
            desc.cullMode = CullMode::Back;
            desc.depthTest = true;
            desc.depthWrite = true;
            desc.depthFormat = DepthFormat::Depth32Float;
            desc.frameConstantsSize = kFrameBytes;
            desc.drawConstantsSize = kDrawBytes;
            desc.debugName = "TestLit"_intern;
            return desc;
        }

        Vector<std::byte> MakeBytes(size_t count, uint8_t fill) {
            return Vector<std::byte>(count, std::byte{fill});
        }

        /// MakeLitDesc() without the color attachment
        PipelineDesc MakeDepthOnlyDesc() {
            PipelineDesc desc = MakeLitDesc();
            desc.colorAttachment = false;
            return desc;
        }

        /// MakeLitDesc() with one more input, taken per instance
        PipelineDesc MakeInstancedDesc() {
            PipelineDesc desc = MakeLitDesc();
            desc.instanceLayout.stride = kInstanceStride;
            desc.instanceLayout.AddAttribute(3, VertexFormat::Float4, 0);
            return desc;
        }

        /// Instances of kInstanceStride bytes, each filled with its number
        Vector<std::byte> MakeInstances(uint32_t count) {
            Vector<std::byte> bytes(size_t{count} * kInstanceStride);
            for (size_t i = 0; i < bytes.size(); ++i) {
                bytes[i] = static_cast<std::byte>(i / kInstanceStride);
            }
            return bytes;
        }

        class NamedRenderTarget : public IRenderTarget {
        public:
            uint32_t GetWidth() const override {
                return kTargetSize;
            }
            uint32_t GetHeight() const override {
                return kTargetSize;
            }
            ColorFormat GetColorFormat() const override {
                return ColorFormat::Output;
            }
            void* GetImGuiTextureId() const override {
                return nullptr;
            }
        };

        /// A device with a pipeline, a vertex and an index buffer and a depth texture, ready to record a pass
        struct Fixture {
            Fixture() {
                auto made = device.CreatePipeline(MakeLitDesc());
                EXPECT_TRUE(made.has_value());
                pipeline = Require(made);
                const Vector<std::byte> vertices(kVertexStride * 4, std::byte{1});
                const Vector<std::byte> indices(kCubeIndexCount * sizeof(uint32_t), std::byte{2});
                vertexBuffer = device.CreateBuffer(BufferDesc{BufferUsage::Vertex, static_cast<uint32_t>(vertices.size()), "vertices"_intern}, {vertices.data(), vertices.size()});
                indexBuffer = device.CreateBuffer(BufferDesc{BufferUsage::Index, static_cast<uint32_t>(indices.size()), "indices"_intern}, {indices.data(), indices.size()});
                depth = device.CreateDepthTexture(kTargetSize, kTargetSize);
            }

            PassDesc MakeDepthPass() const {
                PassDesc pass;
                pass.depth = PassDepth{depth.Get(), PassLoadOp::Clear, 1.0f};
                return pass;
            }

            void BeginBound() {
                device.BeginPass(MakeDepthPass());
                device.SetPipeline(*pipeline);
                device.SetVertexBuffer(*vertexBuffer);
                device.SetIndexBuffer(*indexBuffer, IndexType::Uint32);
            }

            RecordingGpuDevice device;
            IntrusivePtr<IGpuPipeline> pipeline;
            IntrusivePtr<IGpuBuffer> vertexBuffer;
            IntrusivePtr<IGpuBuffer> indexBuffer;
            IntrusivePtr<IGpuDepthTexture> depth;
        };

        /// The constant blocks MakeLitDesc() declares, so that a draw has them
        void SetBlocks(IGpuDevice& device) {
            const Vector<std::byte> frame = MakeBytes(kFrameBytes, 1);
            const Vector<std::byte> draw = MakeBytes(kDrawBytes, 2);
            device.SetConstants(ConstantsSlot::Frame, {frame.data(), frame.size()});
            device.SetConstants(ConstantsSlot::Draw, {draw.data(), draw.size()});
        }

        constexpr uint32_t kStorageStride = 16;

        /// A Fixture whose pipeline reads frame storage
        struct StorageFixture : Fixture {
            StorageFixture() {
                PipelineDesc desc = MakeLitDesc();
                desc.storageStride = kStorageStride;
                auto made = device.CreatePipeline(desc);
                EXPECT_TRUE(made.has_value());
                pipeline = Require(made);
            }

            /// A block of @p count elements, every byte @p value
            GpuFrameStorage Add(uint32_t count, uint8_t value) {
                const Vector<std::byte> bytes(size_t{count} * kStorageStride, std::byte{value});
                return device.AddFrameStorage({bytes.data(), bytes.size()}, kStorageStride);
            }

            void BeginSet() {
                BeginBound();
                SetBlocks(device);
            }

            void Draw() {
                device.DrawIndexed(kCubeIndexCount, 0, 0);
            }
        };

        /// A Fixture whose draws are instanced
        struct InstancedFixture : Fixture {
            InstancedFixture() {
                auto made = device.CreatePipeline(MakeInstancedDesc());
                EXPECT_TRUE(made.has_value());
                pipeline = Require(made);
            }

            GpuFrameInstances Add(uint32_t count) {
                const Vector<std::byte> bytes = MakeInstances(count);
                return device.AddFrameInstances({bytes.data(), bytes.size()}, kInstanceStride);
            }

            void BeginSet() {
                BeginBound();
                SetBlocks(device);
            }

            void Draw(uint32_t instanceCount) {
                device.DrawIndexedInstanced(kCubeIndexCount, 0, 0, instanceCount);
            }
        };

    }  // namespace

    TEST(GpuInterfaceDescTest, PipelineDescDefaultsAreTheTwoDDefaults) {
        const PipelineDesc desc;

        EXPECT_FALSE(desc.depthTest);
        EXPECT_FALSE(desc.depthWrite);
        EXPECT_EQ(desc.depthFormat, DepthFormat::None);
        EXPECT_EQ(desc.blend, BlendMode::Alpha);
        EXPECT_EQ(desc.colorFormat, ColorFormat::Output);
        EXPECT_EQ(desc.cullMode, CullMode::None);
        EXPECT_EQ(desc.frameConstantsSize, 0u);
        EXPECT_EQ(desc.drawConstantsSize, 0u);
    }

    TEST(GpuInterfaceDescTest, PassDescDefaultsToTheBackBufferWithoutDepth) {
        const PassDesc pass;

        EXPECT_EQ(pass.target, nullptr);
        EXPECT_FALSE(pass.depth.has_value());
        EXPECT_EQ(pass.colorLoadOp, PassLoadOp::Clear);
    }

    TEST(GpuInterfaceDescTest, VertexLayoutTakesAtMostTheMaxAttributes) {
        VertexLayout layout;
        for (size_t i = 0; i < kMaxVertexAttributes; ++i) {
            EXPECT_TRUE(layout.AddAttribute(static_cast<uint32_t>(i), VertexFormat::Float4, static_cast<uint32_t>(i) * 16));
        }
        EXPECT_FALSE(layout.AddAttribute(kMaxVertexAttributes, VertexFormat::Float4, 0));
        EXPECT_EQ(layout.attributeCount, kMaxVertexAttributes);
    }

    TEST(GpuInterfaceDescTest, FormatSizes) {
        EXPECT_EQ(VertexFormatSize(VertexFormat::Float2), 8u);
        EXPECT_EQ(VertexFormatSize(VertexFormat::Float3), 12u);
        EXPECT_EQ(VertexFormatSize(VertexFormat::Float4), 16u);
        EXPECT_EQ(VertexFormatSize(VertexFormat::Unorm8x4), 4u);
        EXPECT_EQ(IndexTypeSize(IndexType::Uint16), 2u);
        EXPECT_EQ(IndexTypeSize(IndexType::Uint32), 4u);
    }

    TEST(GpuInterfacePipelineTest, CreatesAPipelineFromADescription) {
        RecordingGpuDevice device;

        auto made = device.CreatePipeline(MakeLitDesc());

        ASSERT_TRUE(made.has_value());
        EXPECT_EQ((*made)->GetDesc().shader, "Lit3D"_intern);
        EXPECT_EQ((*made)->GetDesc().frameConstantsSize, kFrameBytes);
        EXPECT_EQ(device.pipelinesCreated, 1u);
    }

    TEST(GpuInterfacePipelineTest, ConstantsSizeThatIsNotAMultipleOfSixteenIsRefused) {
        RecordingGpuDevice device;
        PipelineDesc desc = MakeLitDesc();
        desc.drawConstantsSize = kDrawBytes - 4;

        auto made = device.CreatePipeline(desc);

        ASSERT_FALSE(made.has_value());
        EXPECT_NE(made.error().find("multiple"), String::npos);
        EXPECT_EQ(device.pipelinesCreated, 0u);
    }

    TEST(GpuInterfacePipelineTest, EachConstantsSlotHasALimitOfItsOwn) {
        RecordingGpuDevice device;
        PipelineDesc frame = MakeLitDesc();
        frame.frameConstantsSize = kMaxFrameConstantsBytes + kConstantsAlignment;
        PipelineDesc draw = MakeLitDesc();
        draw.drawConstantsSize = kMaxDrawConstantsBytes + kConstantsAlignment;

        EXPECT_FALSE(device.CreatePipeline(frame).has_value());
        EXPECT_FALSE(device.CreatePipeline(draw).has_value());

        frame.frameConstantsSize = kMaxFrameConstantsBytes;
        draw.drawConstantsSize = kMaxDrawConstantsBytes;
        EXPECT_TRUE(device.CreatePipeline(frame).has_value());
        EXPECT_TRUE(device.CreatePipeline(draw).has_value());
    }

    TEST(GpuInterfacePipelineTest, DepthStateNeedsADepthFormat) {
        RecordingGpuDevice device;
        PipelineDesc desc = MakeLitDesc();
        desc.depthFormat = DepthFormat::None;

        EXPECT_FALSE(device.CreatePipeline(desc).has_value());

        desc.depthTest = false;
        desc.depthWrite = false;
        EXPECT_TRUE(device.CreatePipeline(desc).has_value());
    }

    TEST(GpuInterfacePipelineTest, APipelineWithoutAColorAttachmentNeedsADepthFormat) {
        RecordingGpuDevice device;
        PipelineDesc desc = MakeDepthOnlyDesc();
        desc.depthTest = false;
        desc.depthWrite = false;
        desc.depthFormat = DepthFormat::None;

        EXPECT_FALSE(device.CreatePipeline(desc).has_value());

        desc.depthFormat = DepthFormat::Depth32Float;
        EXPECT_TRUE(device.CreatePipeline(desc).has_value());
    }

    TEST(GpuInterfacePipelineTest, VertexLayoutMustFitItsStrideWithDistinctLocations) {
        RecordingGpuDevice device;
        PipelineDesc tooWide = MakeLitDesc();
        tooWide.vertexLayout.stride = 16;
        PipelineDesc twice = MakeLitDesc();
        twice.vertexLayout.attributes[1].location = 0;

        EXPECT_FALSE(device.CreatePipeline(tooWide).has_value());
        EXPECT_FALSE(device.CreatePipeline(twice).has_value());
    }

    TEST(GpuInterfacePipelineTest, AnAttributeOffsetThatWrapsTheSumIsRefused) {
        RecordingGpuDevice device;
        PipelineDesc exact = MakeLitDesc();
        exact.instanceLayout.stride = 16;
        exact.instanceLayout.AddAttribute(3, VertexFormat::Float4, 0);
        PipelineDesc wrapping = exact;
        wrapping.instanceLayout.attributes[0].offset = 0xFFFFFFFCu;
        PipelineDesc oneByteOver = exact;
        oneByteOver.instanceLayout.attributes[0].offset = 1;

        EXPECT_TRUE(device.CreatePipeline(exact).has_value()) << "offset + size == stride fits";
        EXPECT_FALSE(device.CreatePipeline(wrapping).has_value()) << "0xFFFFFFFC + 16 wraps to 12";
        EXPECT_FALSE(device.CreatePipeline(oneByteOver).has_value());
    }

    TEST(GpuInterfacePipelineTest, AnInstanceLayoutFitsItsStrideAndSharesNoLocation) {
        RecordingGpuDevice device;
        PipelineDesc instanced = MakeLitDesc();
        instanced.instanceLayout.stride = 32;
        instanced.instanceLayout.AddAttribute(3, VertexFormat::Float4, 0);
        instanced.instanceLayout.AddAttribute(4, VertexFormat::Float4, 16);
        PipelineDesc noStride = instanced;
        noStride.instanceLayout.stride = 0;
        PipelineDesc tooNarrow = instanced;
        tooNarrow.instanceLayout.stride = 16;
        PipelineDesc twice = instanced;
        twice.instanceLayout.attributes[1].location = 3;
        PipelineDesc shared = instanced;
        shared.instanceLayout.attributes[0].location = 0;

        EXPECT_TRUE(device.CreatePipeline(instanced).has_value());
        EXPECT_FALSE(device.CreatePipeline(noStride).has_value());
        EXPECT_FALSE(device.CreatePipeline(tooNarrow).has_value());
        EXPECT_FALSE(device.CreatePipeline(twice).has_value());
        EXPECT_FALSE(device.CreatePipeline(shared).has_value());
    }

    TEST(GpuInterfacePipelineTest, TheEnginesInstanceLayoutFitsTheLimitAndHoldsTheFactorsBehindTheLights) {
        const VertexLayout layout = MakeInstanceDataLayout();

        EXPECT_EQ(layout.attributeCount, kMaxVertexAttributes);
        EXPECT_EQ(layout.stride, sizeof(InstanceData));
        ASSERT_NE(layout.FindAttribute(kInstancePbrLocation), nullptr);
        ASSERT_NE(layout.FindAttribute(kInstanceEmissiveLocation), nullptr);
        EXPECT_EQ(layout.FindAttribute(kInstancePbrLocation)->offset, offsetof(InstanceData, pbr));
        EXPECT_EQ(layout.FindAttribute(kInstanceEmissiveLocation)->offset, offsetof(InstanceData, emissive));
        EXPECT_NE(layout.FindAttribute(kInstanceLightsLocation), nullptr);
    }

    TEST(GpuInterfacePipelineTest, ALayoutOffTheAlignmentOrOverTheLongestStrideIsRefused) {
        constexpr uint32_t kLongestAlignedStride = 252;
        constexpr uint32_t kFirstAlignedStrideOverTheLimit = 256;
        RecordingGpuDevice device;
        PipelineDesc longest = MakeInstancedDesc();
        longest.vertexLayout.stride = kLongestAlignedStride;
        longest.instanceLayout.stride = kLongestAlignedStride;
        EXPECT_TRUE(device.CreatePipeline(longest).has_value());

        for (const bool instance : {false, true}) {
            SCOPED_TRACE(instance ? "instance" : "vertex");
            const auto layoutOf = [instance](PipelineDesc& desc) -> VertexLayout& { return instance ? desc.instanceLayout : desc.vertexLayout; };
            const char* const name = instance ? "the instance layout" : "the vertex layout";
            PipelineDesc oddStride = MakeInstancedDesc();
            layoutOf(oddStride).stride += 2;
            PipelineDesc oddOffset = longest;
            layoutOf(oddOffset).attributes[0].offset = 2;
            PipelineDesc tooLong = longest;
            layoutOf(tooLong).stride = kFirstAlignedStrideOverTheLimit;

            for (const PipelineDesc& refused : {oddStride, oddOffset, tooLong}) {
                const auto made = device.CreatePipeline(refused);
                ASSERT_FALSE(made.has_value());
                EXPECT_NE(made.error().find(name), String::npos) << made.error().c_str();
            }
        }
    }

    TEST(GpuInterfacePipelineTest, EveryLayoutOfTheEngineKeepsTheLimitsOfEveryBackend) {
        for (const PipelineDesc& desc :
             {GpuPainter2D::MakePipelineDesc(BlendMode::Alpha), GpuPainter2D::MakeSpritePipelineDesc("Draw2D"_intern, BlendMode::Alpha, 0), Renderer3D::MakeLitPipelineDesc(),
              Renderer3D::MakeInstancedShadowedLitPipelineDesc(), Renderer3D::MakeSkinnedShadowedLitPipelineDesc(), Renderer3D::MakeBillboardPipelineDesc(BlendMode::Alpha, ColorFormat::Output),
              Renderer3D::MakeSkyPipelineDesc(ColorFormat::Output), MotionPass::MakeObjectPipelineDesc(true), MotionPass::MakeWindPipelineDesc(), MotionPass::MakeReactiveBillboardPipelineDesc(),
              DecalPass::MakePipelineDesc(true, BlendMode::Alpha, ColorFormat::Output), ScreenReflectionPass::MakePipelineDesc(CullMode::Back), UpscalePass::MakePipelineDesc()}) {
            const GpuValidation valid = ValidatePipelineDesc(desc);
            EXPECT_TRUE(valid.has_value()) << desc.debugName.ToStringView().data() << ": " << valid.error_or(String()).c_str();
        }
    }

    TEST(GpuInterfaceTextureTest, PixelsAreRefusedWithoutThemWithASideOfZeroAndOverTheLimit) {
        constexpr uint32_t kLimit = 64;
        const uint8_t pixel = 0;
        EXPECT_TRUE(ValidateTexturePixels(&pixel, kLimit, 1, kLimit).has_value());
        EXPECT_FALSE(ValidateTexturePixels(nullptr, 1, 1, kLimit).has_value());
        EXPECT_FALSE(ValidateTexturePixels(&pixel, 0, 1, kLimit).has_value());
        EXPECT_FALSE(ValidateTexturePixels(&pixel, 1, 0, kLimit).has_value());
        EXPECT_FALSE(ValidateTexturePixels(&pixel, kLimit + 1, 1, kLimit).has_value());
        EXPECT_FALSE(ValidateTexturePixels(&pixel, 1, kLimit + 1, kLimit).has_value());
    }

    TEST(GpuInterfaceTextureTest, ABlockImageHasWholeBlocksAndExactlyTheBytesOfItsLevels) {
        BlockImage image{TextureBlockFormat::Bc7, 8, 4, 2, {}};
        image.blocks.resize(BlockImage::ChainBytes(image.width, image.height, image.levelCount));
        EXPECT_TRUE(ValidateBlockImage(image).has_value());

        BlockImage cut = image;
        cut.blocks.pop_back();
        BlockImage partBlock = image;
        partBlock.width = 6;
        BlockImage noLevels = image;
        noLevels.levelCount = 0;
        noLevels.blocks.clear();
        BlockImage tooManyLevels = image;
        tooManyLevels.levelCount = 5;
        tooManyLevels.blocks.resize(BlockImage::ChainBytes(tooManyLevels.width, tooManyLevels.height, tooManyLevels.levelCount));
        for (const BlockImage* refused : {&cut, &partBlock, &noLevels, &tooManyLevels}) {
            EXPECT_FALSE(ValidateBlockImage(*refused).has_value()) << refused->width << " x " << refused->height << ", " << refused->levelCount << " levels";
        }
    }

    TEST(GpuInterfacePipelineTest, AShaderInputMayComeFromEitherLayout) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        EngineEnvironment::EnsureCoreServices();
        const Optional<ShaderInterface> lit = FindShaderInterface("Lit3D"_intern);
        ASSERT_TRUE(lit.has_value());
        PipelineDesc desc = MakeLitDesc();
        // The last attribute of MakeLitDesc(), location 2
        desc.vertexLayout.attributeCount = 2;
        EXPECT_FALSE(ValidatePipelineShader(desc, *lit).has_value());

        desc.instanceLayout.stride = 8;
        desc.instanceLayout.AddAttribute(2, VertexFormat::Float2, 0);
        EXPECT_TRUE(ValidatePipelineShader(desc, *lit).has_value());
    }

    TEST(GpuInterfacePipelineTest, AShaderIsRequired) {
        RecordingGpuDevice device;
        PipelineDesc desc = MakeLitDesc();
        desc.shader = PoolString{};

        EXPECT_FALSE(device.CreatePipeline(desc).has_value());
    }

    TEST(GpuInterfaceBufferTest, KeepsTheInitialBytesAndZeroFillsTheRest) {
        RecordingGpuDevice device;
        const Vector<std::byte> initial = MakeBytes(4, 7);

        IntrusivePtr<IGpuBuffer> buffer = device.CreateBuffer(BufferDesc{BufferUsage::Vertex, 8, "b"_intern}, {initial.data(), initial.size()});

        ASSERT_TRUE(buffer);
        const auto& bytes = static_cast<RecordedGpuBuffer&>(*buffer).GetBytes();
        ASSERT_EQ(bytes.size(), 8u);
        EXPECT_EQ(bytes[3], std::byte{7});
        EXPECT_EQ(bytes[4], std::byte{0});
        EXPECT_EQ(device.buffersCreated, 1u);
    }

    TEST(GpuInterfaceBufferTest, InitialDataLargerThanTheBufferIsRefused) {
        RecordingGpuDevice device;
        const Vector<std::byte> initial = MakeBytes(16, 1);

        EXPECT_FALSE(device.CreateBuffer(BufferDesc{BufferUsage::Index, 8, "b"_intern}, {initial.data(), initial.size()}));
        EXPECT_FALSE(device.errors.empty());
    }

    TEST(GpuInterfaceDepthTextureTest, HasTheSizeAndFormatItWasMadeWith) {
        RecordingGpuDevice device;

        IntrusivePtr<IGpuDepthTexture> depth = device.CreateDepthTexture(640, 480);

        ASSERT_TRUE(depth);
        EXPECT_EQ(depth->GetWidth(), 640u);
        EXPECT_EQ(depth->GetHeight(), 480u);
        EXPECT_EQ(depth->GetFormat(), DepthFormat::Depth32Float);
        EXPECT_FALSE(device.CreateDepthTexture(0, 480));
    }

    // The pass and draw state rules below (a call outside a pass, a draw without a pipeline, the constants a new pipeline drops, a buffer of the wrong
    // usage, a texture slot past the limit) are checked by RecordingGpuDevice only: the Vulkan device shares the descriptor checks of GpuValidation.h
    // and not these, so the cases are tests of the fake's contract until the state checks move into the engine

    TEST(GpuInterfacePassTest, APassWithDepthIsRecordedWithItsDescription) {
        Fixture f;
        PassDesc pass = f.MakeDepthPass();
        pass.colorLoadOp = PassLoadOp::Load;

        f.device.BeginPass(pass);
        EXPECT_TRUE(f.device.IsPassOpen());
        f.device.EndPass();

        ASSERT_EQ(f.device.commands.size(), 2u);
        const GpuCommand& begin = f.device.commands[0];
        EXPECT_EQ(begin.kind, GpuCommandKind::BeginPass);
        EXPECT_EQ(begin.pass.colorLoadOp, PassLoadOp::Load);
        ASSERT_TRUE(begin.pass.depth.has_value());
        EXPECT_EQ(begin.pass.depth->texture, f.depth.Get());
        EXPECT_EQ(begin.pass.depth->loadOp, PassLoadOp::Clear);
        EXPECT_NEAR(begin.pass.depth->clearValue, 1.0f, kTolerance);
        EXPECT_EQ(f.device.commands[1].kind, GpuCommandKind::EndPass);
        EXPECT_FALSE(f.device.IsPassOpen());
        EXPECT_TRUE(f.device.errors.empty());
    }

    TEST(GpuInterfacePassTest, ADepthClearValueOutsideZeroToOneIsRefused) {
        Fixture f;
        PassDesc pass = f.MakeDepthPass();
        pass.depth->clearValue = 2.0f;

        f.device.BeginPass(pass);

        EXPECT_FALSE(f.device.IsPassOpen());
        EXPECT_EQ(f.device.errors.size(), 1u);
    }

    TEST(GpuInterfacePassTest, ANanDepthClearValueIsRefusedAndTheEndsAreAccepted) {
        Fixture f;
        PassDesc nan = f.MakeDepthPass();
        nan.depth->clearValue = std::numeric_limits<float>::quiet_NaN();
        f.device.BeginPass(nan);
        EXPECT_FALSE(f.device.IsPassOpen());
        EXPECT_EQ(f.device.errors.size(), 1u);

        for (const float value : {0.0f, 1.0f}) {
            PassDesc pass = f.MakeDepthPass();
            pass.depth->clearValue = value;
            f.device.BeginPass(pass);
            EXPECT_TRUE(f.device.IsPassOpen()) << value;
            f.device.EndPass();
        }
        EXPECT_EQ(f.device.errors.size(), 1u);
    }

    TEST(GpuInterfacePassTest, APipelineForAnotherDepthAttachmentCannotBeBound) {
        Fixture f;

        f.device.BeginPass(PassDesc{});
        f.device.SetPipeline(*f.pipeline);

        EXPECT_EQ(f.device.errors.size(), 1u);
        EXPECT_EQ(f.device.CountCommands(GpuCommandKind::SetPipeline), 0u);
    }

    TEST(GpuInterfacePassTest, APassWithoutAColorAttachmentNeedsADepthAttachmentAndNoTarget) {
        Fixture f;
        const IntrusivePtr<NamedRenderTarget> target = New<NamedRenderTarget>();
        PassDesc noDepth;
        noDepth.colorAttachment = false;
        PassDesc withTarget = f.MakeDepthPass();
        withTarget.colorAttachment = false;
        withTarget.target = target.Get();

        f.device.BeginPass(noDepth);
        f.device.BeginPass(withTarget);

        EXPECT_FALSE(f.device.IsPassOpen());
        EXPECT_EQ(f.device.errors.size(), 2u);

        withTarget.target = nullptr;
        f.device.BeginPass(withTarget);
        EXPECT_TRUE(f.device.IsPassOpen());
        EXPECT_EQ(f.device.errors.size(), 2u);
    }

    TEST(GpuInterfacePassTest, APipelineIsBoundOnlyInAPassThatAgreesOnTheColorAttachment) {
        Fixture f;
        const IntrusivePtr<IGpuPipeline> depthOnly = Require(f.device.CreatePipeline(MakeDepthOnlyDesc()));
        PassDesc depthPass = f.MakeDepthPass();
        depthPass.colorAttachment = false;

        f.device.BeginPass(depthPass);
        f.device.SetPipeline(*f.pipeline);
        f.device.SetPipeline(*depthOnly);
        f.device.EndPass();
        f.device.BeginPass(f.MakeDepthPass());
        f.device.SetPipeline(*depthOnly);

        EXPECT_EQ(f.device.errors.size(), 2u);
        const Vector<const GpuCommand*> bound = f.device.CommandsOf(GpuCommandKind::SetPipeline);
        ASSERT_EQ(bound.size(), 1u);
        EXPECT_EQ(bound[0]->pipeline, depthOnly.Get());
    }

    TEST(GpuInterfacePassTest, APipelineIsBoundOnlyInAPassWhoseTargetHasItsColorFormat) {
        Fixture f;
        PipelineDesc floatDesc = MakeLitDesc();
        floatDesc.colorFormat = ColorFormat::Rgba16Float;
        const IntrusivePtr<IGpuPipeline> floatPipeline = Require(f.device.CreatePipeline(floatDesc));
        const IntrusivePtr<RecordedRenderTarget> hdr = New<RecordedRenderTarget>(kTargetSize, kTargetSize, ColorFormat::Rgba16Float);
        const IntrusivePtr<RecordedRenderTarget> ldr = New<RecordedRenderTarget>(kTargetSize, kTargetSize, ColorFormat::Output);
        PassDesc hdrPass = f.MakeDepthPass();
        hdrPass.target = hdr.Get();
        PassDesc ldrPass = f.MakeDepthPass();
        ldrPass.target = ldr.Get();

        f.device.BeginPass(hdrPass);
        f.device.SetPipeline(*f.pipeline);
        f.device.SetPipeline(*floatPipeline);
        f.device.EndPass();
        f.device.BeginPass(ldrPass);
        f.device.SetPipeline(*floatPipeline);
        f.device.EndPass();
        f.device.BeginPass(f.MakeDepthPass());
        f.device.SetPipeline(*floatPipeline);
        f.device.SetPipeline(*f.pipeline);

        ASSERT_EQ(f.device.errors.size(), 3u);
        for (const String& error : f.device.errors) {
            EXPECT_NE(error.find("Output"), String::npos) << error.c_str();
            EXPECT_NE(error.find("Rgba16Float"), String::npos) << error.c_str();
        }
        const Vector<const GpuCommand*> bound = f.device.CommandsOf(GpuCommandKind::SetPipeline);
        ASSERT_EQ(bound.size(), 2u);
        EXPECT_EQ(bound[0]->pipeline, floatPipeline.Get());
        EXPECT_EQ(bound[1]->pipeline, f.pipeline.Get());
    }

    TEST(GpuInterfacePassTest, ADepthOnlyPassHasNoColorFormatToDisagreeAbout) {
        Fixture f;
        PipelineDesc depthOnly = MakeDepthOnlyDesc();
        depthOnly.colorFormat = ColorFormat::Rgba16Float;
        const IntrusivePtr<IGpuPipeline> pipeline = Require(f.device.CreatePipeline(depthOnly));
        PassDesc depthPass = f.MakeDepthPass();
        depthPass.colorAttachment = false;

        f.device.BeginPass(depthPass);
        f.device.SetPipeline(*pipeline);

        EXPECT_TRUE(f.device.errors.empty());
    }

    TEST(GpuInterfaceColorFormatTest, OutputIsAlwaysThereAndFloatFollowsTheDevice) {
        RecordingGpuDevice device;
        PipelineDesc floatDesc = MakeLitDesc();
        floatDesc.colorFormat = ColorFormat::Rgba16Float;

        EXPECT_TRUE(device.SupportsColorFormat(ColorFormat::Output));
        EXPECT_TRUE(device.SupportsColorFormat(ColorFormat::Rgba16Float));
        EXPECT_TRUE(device.CreatePipeline(floatDesc).has_value());

        device.supportsRgba16Float = false;

        EXPECT_TRUE(device.SupportsColorFormat(ColorFormat::Output));
        EXPECT_FALSE(device.SupportsColorFormat(ColorFormat::Rgba16Float));
        EXPECT_FALSE(device.CreatePipeline(floatDesc).has_value());
        EXPECT_TRUE(device.CreatePipeline(MakeLitDesc()).has_value());
    }

    TEST(GpuInterfaceColorFormatTest, ARemadePipelineKeepsItsColorFormat) {
        RecordingGpuDevice device;
        PipelineDesc floatDesc = MakeLitDesc();
        floatDesc.colorFormat = ColorFormat::Rgba16Float;
        IntrusivePtr<IGpuPipeline> pipeline = Require(device.CreatePipeline(floatDesc));

        const IntrusivePtr<IGpuPipeline> again = Require(device.CreatePipeline(pipeline->GetDesc()));

        EXPECT_EQ(again->GetDesc().colorFormat, ColorFormat::Rgba16Float);
    }

    TEST(GpuInterfaceDrawTest, ATargetAnEarlierPassWroteIsKeptWithTheDrawAndSharesTheSlots) {
        Fixture f;
        const IntrusivePtr<RecordedRenderTarget> hdr = New<RecordedRenderTarget>(kTargetSize, kTargetSize, ColorFormat::Rgba16Float);
        const Vector<uint8_t> pixels(4, 255);
        const IntrusivePtr<RecordedTexture> texture = New<RecordedTexture>(pixels, 1, 1);
        const Vector<std::byte> frame = MakeBytes(kFrameBytes, 3);
        const Vector<std::byte> draw = MakeBytes(kDrawBytes, 4);
        PassDesc write;
        write.target = hdr.Get();
        f.device.BeginPass(write);
        f.device.EndPass();
        f.BeginBound();
        f.device.SetConstants(ConstantsSlot::Frame, {frame.data(), frame.size()});
        f.device.SetConstants(ConstantsSlot::Draw, {draw.data(), draw.size()});

        f.device.SetTargetTexture(2, *hdr);
        f.device.DrawIndexed(kCubeIndexCount, 0, 0);
        f.device.SetTexture(2, *texture);
        f.device.DrawIndexed(kCubeIndexCount, 0, 0);

        EXPECT_TRUE(f.device.errors.empty());
        ASSERT_EQ(f.device.draws.size(), 2u);
        EXPECT_EQ(f.device.draws[0].targetTextures[2], hdr.Get());
        EXPECT_EQ(f.device.draws[0].textures[2], nullptr);
        EXPECT_EQ(f.device.draws[1].targetTextures[2], nullptr);
        EXPECT_EQ(f.device.draws[1].textures[2], texture.Get());
    }

    TEST(GpuInterfaceDrawTest, TheLastSlotTakesATextureADepthTextureAndATarget) {
        Fixture f;
        constexpr uint32_t kLast = kMaxTextureSlots - 1;
        const IntrusivePtr<IGpuDepthTexture> shadow = f.device.CreateDepthTexture(kTargetSize, kTargetSize);
        const IntrusivePtr<RecordedRenderTarget> hdr = New<RecordedRenderTarget>(kTargetSize, kTargetSize, ColorFormat::Rgba16Float);
        const Vector<uint8_t> pixels(4, 255);
        const IntrusivePtr<RecordedTexture> texture = New<RecordedTexture>(pixels, 1, 1);
        const Vector<std::byte> frame = MakeBytes(kFrameBytes, 3);
        const Vector<std::byte> draw = MakeBytes(kDrawBytes, 4);
        PassDesc writeDepth;
        writeDepth.colorAttachment = false;
        writeDepth.depth = PassDepth{shadow.Get(), PassLoadOp::Clear, 1.0f};
        f.device.BeginPass(writeDepth);
        f.device.EndPass();
        PassDesc writeTarget;
        writeTarget.target = hdr.Get();
        f.device.BeginPass(writeTarget);
        f.device.EndPass();
        f.BeginBound();
        f.device.SetConstants(ConstantsSlot::Frame, {frame.data(), frame.size()});
        f.device.SetConstants(ConstantsSlot::Draw, {draw.data(), draw.size()});

        f.device.SetTexture(kLast, *texture);
        f.device.DrawIndexed(kCubeIndexCount, 0, 0);
        f.device.SetDepthTexture(kLast, *shadow);
        f.device.DrawIndexed(kCubeIndexCount, 0, 0);
        f.device.SetTargetTexture(kLast, *hdr);
        f.device.DrawIndexed(kCubeIndexCount, 0, 0);

        EXPECT_TRUE(f.device.errors.empty());
        ASSERT_EQ(f.device.draws.size(), 3u);
        EXPECT_EQ(f.device.draws[0].textures[kLast], texture.Get());
        EXPECT_EQ(f.device.draws[1].depthTextures[kLast], shadow.Get());
        EXPECT_EQ(f.device.draws[2].targetTextures[kLast], hdr.Get());
    }

    TEST(GpuInterfaceDrawTest, ATargetNothingWroteTheOpenPassTargetAndABadSlotCannotBeSampled) {
        Fixture f;
        const IntrusivePtr<RecordedRenderTarget> unwritten = New<RecordedRenderTarget>(kTargetSize, kTargetSize, ColorFormat::Rgba16Float);
        const IntrusivePtr<RecordedRenderTarget> open = New<RecordedRenderTarget>(kTargetSize, kTargetSize, ColorFormat::Rgba16Float);
        PassDesc pass;
        pass.target = open.Get();
        f.device.BeginPass(pass);

        f.device.SetTargetTexture(0, *unwritten);
        f.device.SetTargetTexture(0, *open);
        f.device.SetTargetTexture(kMaxTextureSlots, *open);
        f.device.EndPass();
        f.device.SetTargetTexture(0, *open);

        ASSERT_EQ(f.device.errors.size(), 4u);
        EXPECT_NE(f.device.errors[0].find("no earlier pass"), String::npos);
        EXPECT_NE(f.device.errors[1].find("open pass"), String::npos);
        EXPECT_NE(f.device.errors[2].find("slot"), String::npos);
        EXPECT_NE(f.device.errors[3].find("outside a pass"), String::npos);
        EXPECT_EQ(f.device.CountCommands(GpuCommandKind::SetTargetTexture), 0u);
    }

    TEST(GpuInterfacePassTest, CallsOutsideAPassAreRefused) {
        Fixture f;

        f.device.SetPipeline(*f.pipeline);
        f.device.EndPass();
        f.device.DrawIndexed(kCubeIndexCount, 0, 0);

        EXPECT_EQ(f.device.errors.size(), 3u);
        EXPECT_TRUE(f.device.commands.empty());
    }

    TEST(GpuInterfaceDrawTest, ABoundPipelineAndConstantsMakeADraw) {
        Fixture f;
        f.BeginBound();
        const Vector<std::byte> frame = MakeBytes(kFrameBytes, 3);
        const Vector<std::byte> draw = MakeBytes(kDrawBytes, 4);

        f.device.SetConstants(ConstantsSlot::Frame, {frame.data(), frame.size()});
        f.device.SetConstants(ConstantsSlot::Draw, {draw.data(), draw.size()});
        f.device.DrawIndexed(kCubeIndexCount, 0, 0);
        f.device.EndPass();

        EXPECT_TRUE(f.device.errors.empty());
        ASSERT_EQ(f.device.draws.size(), 1u);
        const RecordedDraw& recorded = f.device.draws[0];
        EXPECT_EQ(recorded.pipeline, f.pipeline.Get());
        EXPECT_EQ(recorded.vertexBuffer, f.vertexBuffer.Get());
        EXPECT_EQ(recorded.indexBuffer, f.indexBuffer.Get());
        EXPECT_EQ(recorded.indexCount, kCubeIndexCount);
        EXPECT_EQ(recorded.constants[static_cast<size_t>(ConstantsSlot::Frame)], frame);
        EXPECT_EQ(recorded.constants[static_cast<size_t>(ConstantsSlot::Draw)], draw);
    }

    TEST(GpuInterfaceDrawTest, TwoDrawsShareTheFrameConstantsAndOwnTheirDrawConstants) {
        Fixture f;
        f.BeginBound();
        const Vector<std::byte> frame = MakeBytes(kFrameBytes, 3);
        const Vector<std::byte> first = MakeBytes(kDrawBytes, 4);
        const Vector<std::byte> second = MakeBytes(kDrawBytes, 5);

        f.device.SetConstants(ConstantsSlot::Frame, {frame.data(), frame.size()});
        f.device.SetConstants(ConstantsSlot::Draw, {first.data(), first.size()});
        f.device.DrawIndexed(kCubeIndexCount, 0, 0);
        f.device.SetConstants(ConstantsSlot::Draw, {second.data(), second.size()});
        f.device.DrawIndexed(kCubeIndexCount, 0, 0);
        f.device.EndPass();

        EXPECT_TRUE(f.device.errors.empty());
        ASSERT_EQ(f.device.draws.size(), 2u);
        EXPECT_EQ(f.device.draws[0].constants[static_cast<size_t>(ConstantsSlot::Draw)], first);
        EXPECT_EQ(f.device.draws[1].constants[static_cast<size_t>(ConstantsSlot::Draw)], second);
        EXPECT_EQ(f.device.draws[0].constants[static_cast<size_t>(ConstantsSlot::Frame)], f.device.draws[1].constants[static_cast<size_t>(ConstantsSlot::Frame)]);
        EXPECT_EQ(f.device.CountCommands(GpuCommandKind::SetConstants), 3u);
    }

    TEST(GpuInterfaceDrawTest, ABlockOverTheLimitIsRefusedAndNotRecorded) {
        Fixture f;
        f.BeginBound();
        const Vector<std::byte> tooBig = MakeBytes(kMaxDrawConstantsBytes + kConstantsAlignment, 1);

        f.device.SetConstants(ConstantsSlot::Draw, {tooBig.data(), tooBig.size()});

        ASSERT_EQ(f.device.errors.size(), 1u);
        EXPECT_NE(f.device.errors[0].find("over the limit"), String::npos);
        EXPECT_EQ(f.device.CountCommands(GpuCommandKind::SetConstants), 0u);
    }

    TEST(GpuInterfaceDrawTest, ABlockOfADifferentSizeThanDeclaredIsRefused) {
        Fixture f;
        f.BeginBound();
        const Vector<std::byte> wrong = MakeBytes(kDrawBytes, 1);

        f.device.SetConstants(ConstantsSlot::Frame, {wrong.data(), wrong.size()});

        EXPECT_EQ(f.device.errors.size(), 1u);
        EXPECT_EQ(f.device.CountCommands(GpuCommandKind::SetConstants), 0u);
    }

    TEST(GpuInterfaceDrawTest, ADrawWithoutAPipelineIsRefused) {
        Fixture f;
        f.device.BeginPass(f.MakeDepthPass());
        f.device.SetVertexBuffer(*f.vertexBuffer);
        f.device.SetIndexBuffer(*f.indexBuffer, IndexType::Uint32);

        f.device.DrawIndexed(kCubeIndexCount, 0, 0);

        ASSERT_EQ(f.device.errors.size(), 1u);
        EXPECT_NE(f.device.errors[0].find("without a pipeline"), String::npos);
        EXPECT_TRUE(f.device.draws.empty());
    }

    TEST(GpuInterfaceDrawTest, ADrawNeedsEveryDeclaredConstantsBlock) {
        Fixture f;
        f.BeginBound();
        const Vector<std::byte> frame = MakeBytes(kFrameBytes, 3);
        f.device.SetConstants(ConstantsSlot::Frame, {frame.data(), frame.size()});

        f.device.DrawIndexed(kCubeIndexCount, 0, 0);

        EXPECT_EQ(f.device.errors.size(), 1u);
        EXPECT_TRUE(f.device.draws.empty());
    }

    TEST(GpuInterfaceDrawTest, SettingAPipelineAgainInvalidatesTheConstants) {
        Fixture f;
        f.BeginBound();
        const Vector<std::byte> frame = MakeBytes(kFrameBytes, 3);
        const Vector<std::byte> draw = MakeBytes(kDrawBytes, 4);
        f.device.SetConstants(ConstantsSlot::Frame, {frame.data(), frame.size()});
        f.device.SetConstants(ConstantsSlot::Draw, {draw.data(), draw.size()});

        f.device.SetPipeline(*f.pipeline);
        f.device.DrawIndexed(kCubeIndexCount, 0, 0);

        EXPECT_EQ(f.device.errors.size(), 1u);
        EXPECT_TRUE(f.device.draws.empty());
    }

    TEST(GpuInterfaceDrawTest, BuffersOfTheWrongUsageAreRefused) {
        Fixture f;
        f.device.BeginPass(f.MakeDepthPass());

        f.device.SetVertexBuffer(*f.indexBuffer);
        f.device.SetIndexBuffer(*f.vertexBuffer, IndexType::Uint16);

        EXPECT_EQ(f.device.errors.size(), 2u);
    }

    TEST(GpuInterfaceDrawTest, TexturesViewportAndScissorAreKeptWithTheDraw) {
        Fixture f;
        f.BeginBound();
        const Vector<uint8_t> pixels(4, 255);
        const IntrusivePtr<RecordedTexture> texture = New<RecordedTexture>(pixels, 1, 1);
        const Vector<std::byte> frame = MakeBytes(kFrameBytes, 3);
        const Vector<std::byte> draw = MakeBytes(kDrawBytes, 4);
        f.device.SetConstants(ConstantsSlot::Frame, {frame.data(), frame.size()});
        f.device.SetConstants(ConstantsSlot::Draw, {draw.data(), draw.size()});

        f.device.SetTexture(0, *texture);
        f.device.SetViewport(Rect{0.0f, 0.0f, 100.0f, 50.0f});
        f.device.SetScissor(Rect{10.0f, 10.0f, 20.0f, 20.0f});
        f.device.DrawIndexed(6, 3, -2);
        f.device.SetTexture(kMaxTextureSlots, *texture);

        ASSERT_EQ(f.device.draws.size(), 1u);
        const RecordedDraw& recorded = f.device.draws[0];
        EXPECT_EQ(recorded.textures[0], texture.Get());
        EXPECT_NEAR(recorded.viewport.w, 100.0f, kTolerance);
        EXPECT_NEAR(recorded.scissor.x, 10.0f, kTolerance);
        EXPECT_EQ(recorded.firstIndex, 3u);
        EXPECT_EQ(recorded.vertexOffset, -2);
        EXPECT_EQ(f.device.errors.size(), 1u);
    }

    TEST(GpuInterfaceDrawTest, ADepthTextureAnEarlierPassWroteIsKeptWithTheDrawAndSharesTheSlots) {
        Fixture f;
        const IntrusivePtr<IGpuDepthTexture> shadow = f.device.CreateDepthTexture(kTargetSize, kTargetSize);
        const Vector<uint8_t> pixels(4, 255);
        const IntrusivePtr<RecordedTexture> texture = New<RecordedTexture>(pixels, 1, 1);
        const Vector<std::byte> frame = MakeBytes(kFrameBytes, 3);
        const Vector<std::byte> draw = MakeBytes(kDrawBytes, 4);
        PassDesc write;
        write.colorAttachment = false;
        write.depth = PassDepth{shadow.Get(), PassLoadOp::Clear, 1.0f};
        f.device.BeginPass(write);
        f.device.EndPass();
        f.BeginBound();
        f.device.SetConstants(ConstantsSlot::Frame, {frame.data(), frame.size()});
        f.device.SetConstants(ConstantsSlot::Draw, {draw.data(), draw.size()});

        f.device.SetTexture(1, *texture);
        f.device.SetDepthTexture(1, *shadow);
        f.device.DrawIndexed(kCubeIndexCount, 0, 0);
        f.device.SetTexture(1, *texture);
        f.device.DrawIndexed(kCubeIndexCount, 0, 0);

        EXPECT_TRUE(f.device.errors.empty());
        ASSERT_EQ(f.device.draws.size(), 2u);
        EXPECT_EQ(f.device.draws[0].depthTextures[1], shadow.Get());
        EXPECT_EQ(f.device.draws[0].textures[1], nullptr);
        EXPECT_EQ(f.device.draws[1].depthTextures[1], nullptr);
        EXPECT_EQ(f.device.draws[1].textures[1], texture.Get());
        EXPECT_EQ(f.device.CountCommands(GpuCommandKind::SetDepthTexture), 1u);
    }

    TEST(GpuInterfaceDrawTest, ADepthTextureNothingWroteAndTheOpenPassAttachmentCannotBeSampled) {
        Fixture f;
        const IntrusivePtr<IGpuDepthTexture> unwritten = f.device.CreateDepthTexture(kTargetSize, kTargetSize);
        // The depth texture of the fixture is written by an earlier pass, and the attachment of the open one
        f.device.BeginPass(f.MakeDepthPass());
        f.device.EndPass();
        f.device.BeginPass(f.MakeDepthPass());

        f.device.SetDepthTexture(0, *unwritten);
        f.device.SetDepthTexture(0, *f.depth);
        f.device.SetDepthTexture(kMaxTextureSlots, *f.depth);

        ASSERT_EQ(f.device.errors.size(), 3u);
        EXPECT_NE(f.device.errors[0].find("no earlier pass"), String::npos);
        EXPECT_NE(f.device.errors[1].find("open pass"), String::npos);
        EXPECT_EQ(f.device.CountCommands(GpuCommandKind::SetDepthTexture), 0u);
    }

    TEST(GpuInterfaceFrameGeometryTest, IsCopiedAndStandsForBothBuffersOfADraw) {
        Fixture fixture;
        fixture.device.BeginPass(fixture.MakeDepthPass());
        fixture.device.SetPipeline(*fixture.pipeline);
        SetBlocks(fixture.device);
        Vector<std::byte> vertices = MakeBytes(kVertexStride * 3, 7);
        Vector<uint32_t> indices{0, 1, 2};
        fixture.device.SetFrameGeometry(vertices, indices);
        vertices.assign(vertices.size(), std::byte{9});
        indices.assign(indices.size(), 2);
        fixture.device.DrawIndexed(3, 0, 0);
        fixture.device.EndPass();

        EXPECT_TRUE(fixture.device.errors.empty()) << fixture.device.errors.front().c_str();
        ASSERT_EQ(fixture.device.draws.size(), 1u);
        const RecordedDraw& draw = fixture.device.draws[0];
        EXPECT_EQ(draw.vertexBuffer, nullptr);
        EXPECT_EQ(draw.indexBuffer, nullptr);
        EXPECT_EQ(draw.indexType, IndexType::Uint32);
        EXPECT_EQ(draw.frameVertices, MakeBytes(kVertexStride * 3, 7));
        EXPECT_EQ(draw.frameIndices, (Vector<uint32_t>{0, 1, 2}));
    }

    TEST(GpuInterfaceFrameGeometryTest, ABufferCallReplacesItsKindAloneAndTheIndexRangeFollows) {
        Fixture fixture;
        fixture.BeginBound();
        SetBlocks(fixture.device);
        const Vector<std::byte> vertices = MakeBytes(kVertexStride * 3, 7);
        const Vector<uint32_t> indices{0, 1, 2};
        fixture.device.SetFrameGeometry(vertices, indices);
        fixture.device.DrawIndexed(4, 0, 0);  // past the three frame indices, though the buffer bound before holds more
        fixture.device.SetVertexBuffer(*fixture.vertexBuffer);
        fixture.device.DrawIndexed(3, 0, 0);
        fixture.device.SetIndexBuffer(*fixture.indexBuffer, IndexType::Uint32);
        fixture.device.DrawIndexed(kCubeIndexCount, 0, 0);
        fixture.device.EndPass();

        EXPECT_EQ(fixture.device.errors.size(), 1u);
        ASSERT_EQ(fixture.device.draws.size(), 2u);
        EXPECT_EQ(fixture.device.draws[0].vertexBuffer, fixture.vertexBuffer.Get());
        EXPECT_TRUE(fixture.device.draws[0].frameVertices.empty());
        EXPECT_EQ(fixture.device.draws[0].frameIndices, indices);
        EXPECT_EQ(fixture.device.draws[1].indexBuffer, fixture.indexBuffer.Get());
        EXPECT_TRUE(fixture.device.draws[1].frameIndices.empty());
    }

    TEST(GpuInterfaceFrameGeometryTest, EmptyDataIsRefusedAndLeavesWhatIsBound) {
        Fixture fixture;
        fixture.BeginBound();
        SetBlocks(fixture.device);
        const Vector<std::byte> vertices = MakeBytes(kVertexStride * 3, 7);
        const Vector<uint32_t> indices{0, 1, 2};
        fixture.device.SetFrameGeometry({}, indices);
        fixture.device.SetFrameGeometry(vertices, {});
        fixture.device.DrawIndexed(kCubeIndexCount, 0, 0);
        fixture.device.EndPass();

        EXPECT_EQ(fixture.device.errors.size(), 2u);
        EXPECT_EQ(fixture.device.CountCommands(GpuCommandKind::SetFrameGeometry), 0u);
        ASSERT_EQ(fixture.device.draws.size(), 1u);
        EXPECT_EQ(fixture.device.draws[0].vertexBuffer, fixture.vertexBuffer.Get());
    }

    TEST(GpuInterfaceFrameGeometryTest, LivesNoLongerThanThePass) {
        Fixture fixture;
        const Vector<std::byte> vertices = MakeBytes(kVertexStride * 3, 7);
        const Vector<uint32_t> indices{0, 1, 2};
        fixture.device.SetFrameGeometry(vertices, indices);  // no pass is open
        EXPECT_EQ(fixture.device.errors.size(), 1u);

        fixture.device.BeginPass(fixture.MakeDepthPass());
        fixture.device.SetFrameGeometry(vertices, indices);
        fixture.device.EndPass();
        fixture.device.BeginPass(fixture.MakeDepthPass());
        fixture.device.SetPipeline(*fixture.pipeline);
        SetBlocks(fixture.device);
        fixture.device.DrawIndexed(3, 0, 0);
        fixture.device.EndPass();

        EXPECT_EQ(fixture.device.errors.size(), 2u);
        EXPECT_TRUE(fixture.device.draws.empty());
    }

    TEST(GpuInterfaceInstanceTest, ABlockAddedOutsideAPassIsDrawnFromInEveryLaterOne) {
        InstancedFixture f;
        const GpuFrameInstances block = f.Add(4);
        ASSERT_EQ(block.count, 4u);
        EXPECT_EQ(block.stride, kInstanceStride);

        f.BeginSet();
        f.device.SetFrameInstances(block, 0);
        f.Draw(4);
        f.device.EndPass();
        f.BeginSet();
        f.device.SetFrameInstances(block, 1);
        f.device.SetPipeline(*f.pipeline);
        SetBlocks(f.device);
        f.Draw(3);
        f.device.EndPass();

        EXPECT_TRUE(f.device.errors.empty());
        ASSERT_EQ(f.device.draws.size(), 2u);
        EXPECT_EQ(f.device.draws[0].instanceCount, 4u);
        EXPECT_EQ(f.device.draws[1].instanceCount, 3u);
        EXPECT_EQ(f.device.draws[1].instanceBytes.size(), 3u * kInstanceStride);
        EXPECT_EQ(f.device.draws[1].InstanceAs<uint8_t>(0), 1u);
        EXPECT_EQ(f.device.draws[1].InstanceAs<uint8_t>(2), 3u);
    }

    TEST(GpuInterfaceInstanceTest, AnInstancedDrawNeedsABlockOfItsStrideThatHoldsEveryInstance) {
        InstancedFixture f;
        const GpuFrameInstances block = f.Add(4);
        const Vector<std::byte> narrowBytes = MakeBytes(32, 1);
        const GpuFrameInstances narrow = f.device.AddFrameInstances({narrowBytes.data(), narrowBytes.size()}, 8);
        f.BeginSet();

        f.Draw(1);  // nothing set
        f.device.SetFrameInstances(narrow, 0);
        f.Draw(1);
        f.device.SetFrameInstances(block, 4);  // refused
        f.device.SetFrameInstances(block, 1);
        f.Draw(4);
        f.device.SetFrameInstances({}, 0);  // gives up the block
        f.Draw(1);
        f.device.SetFrameInstances(block, 0);
        f.device.EndPass();
        f.BeginSet();
        f.Draw(1);  // the binding ended with the pass

        EXPECT_EQ(f.device.errors.size(), 6u);
        EXPECT_TRUE(f.device.draws.empty());
    }

    TEST(GpuInterfaceInstanceTest, APipelineWithoutAnInstanceLayoutDrawsOneInstanceAtMost) {
        Fixture f;
        f.BeginBound();
        SetBlocks(f.device);

        f.device.DrawIndexedInstanced(kCubeIndexCount, 0, 0, 2);
        EXPECT_EQ(f.device.errors.size(), 1u);
        f.device.DrawIndexedInstanced(kCubeIndexCount, 0, 0, 0);
        EXPECT_TRUE(f.device.draws.empty());
        f.device.DrawIndexedInstanced(kCubeIndexCount, 0, 0, 1);

        EXPECT_EQ(f.device.errors.size(), 1u);
        ASSERT_EQ(f.device.draws.size(), 1u);
        EXPECT_EQ(f.device.draws[0].instanceCount, 1u);
    }

    TEST(GpuInterfaceInstanceTest, InstanceDataThatIsNoWholeNumberOfStridesOfFourIsRefused) {
        RecordingGpuDevice device;
        const Vector<std::byte> bytes = MakeBytes(24, 1);

        EXPECT_TRUE(device.AddFrameInstances({}, 8).Empty());
        EXPECT_TRUE(device.AddFrameInstances({bytes.data(), bytes.size()}, 0).Empty());
        EXPECT_TRUE(device.AddFrameInstances({bytes.data(), bytes.size()}, 6).Empty());
        EXPECT_TRUE(device.AddFrameInstances({bytes.data(), bytes.size()}, 16).Empty());

        EXPECT_EQ(device.errors.size(), 4u);
        EXPECT_EQ(device.AddFrameInstances({bytes.data(), bytes.size()}, 8).count, 3u);
    }

    TEST(GpuInterfaceInstanceTest, ABlockOfAnEarlierFrameIsRefused) {
        InstancedFixture f;
        const GpuFrameInstances stale = f.Add(2);
        f.device.NewFrame();
        const GpuFrameInstances fresh = f.Add(2);
        f.BeginSet();

        f.device.SetFrameInstances(stale, 0);
        f.Draw(2);
        EXPECT_EQ(f.device.errors.size(), 2u);
        EXPECT_TRUE(f.device.draws.empty());

        f.device.SetFrameInstances(fresh, 0);
        f.Draw(2);
        EXPECT_EQ(f.device.draws.size(), 1u);
    }

    TEST(GpuInterfaceInstanceTest, AnInstanceBufferIsTheSameBindingAsABlockAndKeepsOverAFrame) {
        InstancedFixture f;
        const Vector<std::byte> bytes = MakeBytes(3 * kInstanceStride, 7);
        const IntrusivePtr<IGpuBuffer> buffer = f.device.CreateBuffer({BufferUsage::Vertex, 3 * kInstanceStride, {}}, {bytes.data(), bytes.size()});
        const IntrusivePtr<IGpuBuffer> indices = f.device.CreateBuffer({BufferUsage::Index, 3 * kInstanceStride, {}}, {});
        f.device.NewFrame();
        const GpuFrameInstances block = f.Add(4);
        f.BeginSet();

        f.device.SetInstanceBuffer(*buffer, kInstanceStride, 1);
        f.Draw(2);
        f.device.SetInstanceBuffer(*indices, kInstanceStride, 0);  // refused, as are the three below
        f.device.SetInstanceBuffer(*buffer, 0, 0);
        f.device.SetInstanceBuffer(*buffer, kInstanceStride + 2, 0);
        f.device.SetInstanceBuffer(*buffer, kInstanceStride, 3);
        f.Draw(2);  // the refused calls left the binding
        f.Draw(3);  // past the buffer
        f.device.SetFrameInstances(block, 0);
        f.Draw(4);
        f.device.EndPass();

        EXPECT_EQ(f.device.errors.size(), 5u);
        ASSERT_EQ(f.device.draws.size(), 3u);
        EXPECT_EQ(f.device.draws[0].instanceBuffer, buffer.Get());
        EXPECT_EQ(f.device.draws[0].instanceBytes, (Vector<std::byte>(bytes.begin() + kInstanceStride, bytes.end())));
        EXPECT_EQ(f.device.draws[1].instanceBytes, f.device.draws[0].instanceBytes);
        EXPECT_EQ(f.device.draws[2].instanceBuffer, nullptr);
    }

    TEST(GpuInterfaceStorageTest, ABlockAddedOutsideAPassIsSeenInEveryLaterOneAndKeptOverAPipeline) {
        StorageFixture f;
        const GpuFrameStorage first = f.Add(2, 1);
        const GpuFrameStorage second = f.Add(3, 2);
        ASSERT_EQ(second.count, 3u);

        f.BeginSet();
        f.device.SetFrameStorage(first);
        f.Draw();
        f.device.EndPass();
        f.BeginSet();
        f.device.SetFrameStorage(second);
        f.device.SetPipeline(*f.pipeline);
        SetBlocks(f.device);
        f.Draw();
        f.device.EndPass();

        EXPECT_TRUE(f.device.errors.empty());
        ASSERT_EQ(f.device.draws.size(), 2u);
        EXPECT_EQ(f.device.draws[0].storageBytes, Vector<std::byte>(2 * kStorageStride, std::byte{1}));
        EXPECT_EQ(f.device.draws[1].storageBytes, Vector<std::byte>(3 * kStorageStride, std::byte{2}));
    }

    TEST(GpuInterfaceStorageTest, ADrawOfAPipelineThatReadsStorageNeedsABlockOfItsStride) {
        StorageFixture f;
        const GpuFrameStorage block = f.Add(2, 1);
        const Vector<std::byte> narrowBytes = MakeBytes(32, 1);
        const GpuFrameStorage narrow = f.device.AddFrameStorage({narrowBytes.data(), narrowBytes.size()}, 8);
        f.BeginSet();

        f.Draw();  // nothing set
        f.device.SetFrameStorage(narrow);
        f.Draw();
        f.device.SetFrameStorage(block);
        f.device.SetFrameStorage({});  // gives up the block
        f.Draw();
        f.device.SetFrameStorage(block);
        f.device.EndPass();
        f.BeginSet();
        f.Draw();  // the binding ended with the pass

        EXPECT_EQ(f.device.errors.size(), 4u);
        EXPECT_TRUE(f.device.draws.empty());
    }

    TEST(GpuInterfaceStorageTest, APipelineWithoutStorageDrawsWithABlockBound) {
        Fixture f;
        const Vector<std::byte> bytes = MakeBytes(32, 1);
        const GpuFrameStorage block = f.device.AddFrameStorage({bytes.data(), bytes.size()}, kStorageStride);
        f.BeginBound();
        SetBlocks(f.device);
        f.device.SetFrameStorage(block);
        f.device.DrawIndexed(kCubeIndexCount, 0, 0);

        EXPECT_TRUE(f.device.errors.empty());
        ASSERT_EQ(f.device.draws.size(), 1u);
        EXPECT_TRUE(f.device.draws[0].storageBytes.empty());
    }

    TEST(GpuInterfaceStorageTest, ABlockOfAnEarlierFrameAndDataOfNoWholeElementsAreRefused) {
        StorageFixture f;
        const GpuFrameStorage stale = f.Add(2, 1);
        f.device.NewFrame();
        const Vector<std::byte> bytes = MakeBytes(24, 1);
        EXPECT_TRUE(f.device.AddFrameStorage({}, kStorageStride).Empty());
        EXPECT_TRUE(f.device.AddFrameStorage({bytes.data(), bytes.size()}, kStorageStride).Empty());
        f.BeginSet();

        f.device.SetFrameStorage(stale);
        f.Draw();

        EXPECT_EQ(f.device.errors.size(), 4u);
        EXPECT_TRUE(f.device.draws.empty());
    }

    TEST(GpuInterfaceStorageTest, StorageComesWithAFrameBlockAndTheStrideTheShaderReads) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        EngineEnvironment::EnsureCoreServices();
        PipelineDesc desc = Renderer3D::MakeSkinnedLitPipelineDesc();
        const Optional<ShaderInterface> declared = FindShaderInterface(desc.shader);
        ASSERT_TRUE(declared.has_value());
        EXPECT_TRUE(ValidatePipelineDesc(desc));
        EXPECT_TRUE(ValidatePipelineShader(desc, *declared));

        desc.storageStride *= 2;
        EXPECT_FALSE(ValidatePipelineShader(desc, *declared));
        desc.frameConstantsSize = 0;
        EXPECT_FALSE(ValidatePipelineDesc(desc));
    }

    TEST(GpuInterfaceStorageTest, EveryShaderTheEngineDrawsWithDeclaresWhatItsPipelineDescriptionSays) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        EngineEnvironment::EnsureCoreServices();
        const Vector<PipelineDesc> descs{GpuPainter2D::MakePipelineDesc(BlendMode::Alpha),
                                         Renderer3D::MakeLitPipelineDesc(),
                                         Renderer3D::MakeShadowedLitPipelineDesc(),
                                         Renderer3D::MakeShadowDepthPipelineDesc(),
                                         Renderer3D::MakeInstancedLitPipelineDesc(),
                                         Renderer3D::MakeInstancedShadowedLitPipelineDesc(),
                                         Renderer3D::MakeInstancedShadowDepthPipelineDesc(),
                                         Renderer3D::MakeInstancedCutoutShadowDepthPipelineDesc(),
                                         Renderer3D::MakeInstancedWindShadowDepthPipelineDesc(),
                                         Renderer3D::MakeInstancedSurfaceLitPipelineDesc(),
                                         Renderer3D::MakeInstancedSurfaceShadowedLitPipelineDesc(),
                                         Renderer3D::MakeInstancedFadeLitPipelineDesc(),
                                         Renderer3D::MakeInstancedShadowedFadeLitPipelineDesc(),
                                         Renderer3D::MakeInstancedFadeShadowDepthPipelineDesc(),
                                         Renderer3D::MakeSkinnedLitPipelineDesc(),
                                         Renderer3D::MakeSkinnedShadowedLitPipelineDesc(),
                                         Renderer3D::MakeSkinnedShadowDepthPipelineDesc(),
                                         Renderer3D::MakeSkinnedFadeLitPipelineDesc(),
                                         Renderer3D::MakeSkinnedShadowedFadeLitPipelineDesc(),
                                         Renderer3D::MakeSkyPipelineDesc(ColorFormat::Output),
                                         Renderer3D::MakeBillboardPipelineDesc(BlendMode::Alpha, ColorFormat::Output),
                                         PostChain::MakeTonemapPipelineDesc(Tonemap::Aces),
                                         PostChain::MakeTonemapPipelineDesc(Tonemap::Agx),
                                         PostChain::MakeViewPipelineDesc(PostView::Depth),
                                         PostChain::MakeViewPipelineDesc(PostView::Normals),
                                         PostChain::MakeViewPipelineDesc(PostView::Motion),
                                         MotionPass::MakeCameraPipelineDesc(),
                                         TemporalChain::MakePipelineDesc(TemporalPass::Resolve),
                                         TemporalChain::MakePipelineDesc(TemporalPass::Sharpen),
                                         MotionPass::MakeObjectPipelineDesc(false),
                                         MotionPass::MakeObjectPipelineDesc(true),
                                         BloomChain::MakePipelineDesc(BloomStep::Threshold),
                                         BloomChain::MakePipelineDesc(BloomStep::Downsample),
                                         BloomChain::MakePipelineDesc(BloomStep::Upsample),
                                         DepthOfFieldChain::MakePipelineDesc(DepthOfFieldStep::Prefilter),
                                         DepthOfFieldChain::MakePipelineDesc(DepthOfFieldStep::Gather),
                                         DepthOfFieldChain::MakePipelineDesc(DepthOfFieldStep::Fill),
                                         DepthOfFieldChain::MakePipelineDesc(DepthOfFieldStep::Composite),
                                         MotionBlurChain::MakePipelineDesc(MotionBlurStep::TileX),
                                         MotionBlurChain::MakePipelineDesc(MotionBlurStep::TileY),
                                         MotionBlurChain::MakePipelineDesc(MotionBlurStep::Neighbors),
                                         MotionBlurChain::MakePipelineDesc(MotionBlurStep::Gather),
                                         ScreenReflectionPass::MakePipelineDesc(CullMode::Back),
                                         ScreenReflectionSource::MakeCopyPipelineDesc(),
                                         ScreenReflectionSource::MakeDownsamplePipelineDesc(),
                                         LdrChain::MakePipelineDesc(LdrPass::Fxaa),
                                         LdrChain::MakePipelineDesc(LdrPass::GradeLut),
                                         LdrChain::MakePipelineDesc(LdrPass::GradeVignette),
                                         LdrChain::MakePipelineDesc(LdrPass::GradeLutVignette),
                                         UpscalePass::MakePipelineDesc(),
                                         AmbientOcclusionPass::MakeOcclusionPipelineDesc(),
                                         AmbientOcclusionPass::MakeBlurPipelineDesc(),
                                         DecalPass::MakePipelineDesc(false, BlendMode::Alpha, ColorFormat::Output),
                                         DecalPass::MakePipelineDesc(true, BlendMode::Multiply, ColorFormat::Rgba16Float)};
        for (const PipelineDesc& desc : descs) {
            const Optional<ShaderInterface> declared = FindShaderInterface(desc.shader);
            ASSERT_TRUE(declared.has_value()) << desc.shader.CStr();
            EXPECT_TRUE(ValidatePipelineDesc(desc)) << desc.shader.CStr();
            const GpuValidation valid = ValidatePipelineShader(desc, *declared);
            EXPECT_TRUE(valid.has_value()) << desc.shader.CStr() << ": " << (valid ? "" : valid.error().c_str());
        }
    }

    TEST(GpuInterfaceStorageTest, TheSurfaceShadersDeclareTheirMapsBehindTheColourAndTheShadowThenTheEnvironmentAndTheOcclusionInTheOrderOfTheSlots) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        EngineEnvironment::EnsureCoreServices();
        const Vector<String> maps{"normalMap", "metallicRoughnessMap", "occlusionMap", "emissiveMap"};
        struct Case {
            ShaderId shader;
            bool shadowed;
            bool surface;
        };
        const Array<Case, 10> cases{Case{ShaderIds::lit3DInstanced, false, false},
                                    Case{ShaderIds::lit3DShadowedInstanced, true, false},
                                    Case{ShaderIds::lit3DSurfaceInstanced, false, true},
                                    Case{ShaderIds::lit3DSurfaceShadowedInstanced, true, true},
                                    Case{ShaderIds::lit3DSkinned, false, true},
                                    Case{ShaderIds::lit3DSkinnedShadowed, true, true},
                                    Case{ShaderIds::lit3DSurfaceFadeInstanced, false, true},
                                    Case{ShaderIds::lit3DSurfaceShadowedFadeInstanced, true, true},
                                    Case{ShaderIds::lit3DSkinnedFade, false, true},
                                    Case{ShaderIds::lit3DSkinnedShadowedFade, true, true}};
        for (const Case& test : cases) {
            SCOPED_TRACE(test.shader.CStr());
            const CompiledShader* compiled = CoreManager::GetShaderLibrary().Resolve(test.shader);
            ASSERT_NE(compiled, nullptr);
            Vector<String> wanted{"baseColor"};
            if (test.shadowed) {
                wanted.push_back("shadowMap");
            }
            if (test.surface) {
                wanted.insert(wanted.end(), maps.begin(), maps.end());
            }
            // The environment's texture is the last numbered one of every instanced lit shader, and the screen texture follows it
            wanted.push_back("environmentMap");
            wanted.push_back("ambientOcclusionMap");
            EXPECT_TRUE(compiled->reflection.screenTexture);
            EXPECT_EQ(compiled->reflection.textureNames, wanted);
            EXPECT_EQ(compiled->reflection.textureSlots, wanted.size());
        }
    }

    TEST(RendererGpuDeviceTest, ARendererWithoutADeviceAnswersNull) {
        RecordingRenderer renderer;

        EXPECT_EQ(renderer.GetGpuDevice(), nullptr);
        EXPECT_FALSE(renderer.GetNoGpuDeviceReason().empty());
    }

    TEST(RendererGpuDeviceTest, RequireGpuDeviceNamesTheRendererAndTheReasonWhenThereIsNone) {
        RecordingRenderer renderer;

        auto required = RequireGpuDevice(renderer);

        ASSERT_FALSE(required.has_value());
        EXPECT_NE(required.error().find("IRenderer"), String::npos);
        EXPECT_NE(required.error().find(renderer.GetNoGpuDeviceReason()), String::npos);
    }

    TEST(RendererGpuDeviceTest, RequireGpuDeviceGivesTheDeviceOfTheRenderer) {
        RecordingRenderer renderer;
        IntrusivePtr<RecordingGpuDevice> device = New<RecordingGpuDevice>();
        renderer.SetGpuDevice(device);

        auto required = RequireGpuDevice(renderer);

        ASSERT_TRUE(required.has_value());
        EXPECT_EQ(*required, device.Get());
    }

    TEST(RendererGpuDeviceTest, TheSDLRendererSaysItHasNo3D) {
        IntrusivePtr<SDLRendererBackend> renderer = New<SDLRendererBackend>();

        EXPECT_EQ(renderer->GetGpuDevice(), nullptr);
        auto required = RequireGpuDevice(*renderer);
        ASSERT_FALSE(required.has_value());
        EXPECT_NE(required.error().find("SDLRendererBackend"), String::npos);
        EXPECT_NE(required.error().find("no depth buffer"), String::npos);
    }

    TEST(RendererGpuDeviceTest, AGpuDeviceChangesNothingOf2DDrawing) {
        RecordingRenderer renderer;
        renderer.SetGpuDevice(New<RecordingGpuDevice>());

        renderer.DrawFilledRect(1.0f, 2.0f, 3.0f, 4.0f, Color{255, 0, 0, 255});

        ASSERT_EQ(renderer.calls.size(), 1u);
        EXPECT_EQ(At(renderer.calls, 0).kind, DrawKind::Rect);
    }

}  // namespace BECore::Tests
