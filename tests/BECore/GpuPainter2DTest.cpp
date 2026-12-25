#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/Gpu/GpuPainter2D.h>
#include <BECore/Renderer/Material/MaterialResource.h>
#include <BECore/Renderer/RenderBatch.h>
#include <BECore/ShaderTestSupport.h>
#include <Common/AllocCheck.h>
#include <Common/LogRecorder.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kWidth = 200;
        constexpr uint32_t kHeight = 100;
        const Color kRed{255, 0, 0, 255};

        RenderBatch MakeBatch(const IntrusivePtr<ITexture>& texture, BlendMode blend = BlendMode::Alpha) {
            RenderBatch batch;
            batch.texture = texture;
            batch.blend = blend;
            batch.AddQuad({Vec2{1, 2}, Vec2{11, 2}, Vec2{1, 12}, Vec2{11, 12}}, {Vec2{0, 0}, Vec2{1, 0}, Vec2{0, 1}, Vec2{1, 1}}, kRed);
            return batch;
        }

        constexpr StringView kSpriteShader = "RecordedSprite";
        constexpr uint32_t kSpriteBlockBytes = 32;
        constexpr Vec4 kSpriteValues{0.25f, 0.5f, 0.75f, 1.0f};

        /// A material of the sprite shader kSpriteShader, which the library has to hold
        IntrusivePtr<MaterialResource> MakeSpriteMaterial() {
            MaterialAsset asset;
            asset.shader = PoolString::Intern(kSpriteShader);
            return MaterialResource::Create("painter.material.xml"_intern, std::move(asset));
        }

        RenderBatch MakeMaterialBatch(const IntrusivePtr<MaterialResource>& material, const IntrusivePtr<ITexture>& texture, BlendMode blend = BlendMode::Alpha) {
            RenderBatch batch;
            batch.texture = texture;
            batch.material = material;
            batch.blend = blend;
            batch.AddQuad({Vec2{1, 2}, Vec2{11, 2}, Vec2{1, 12}, Vec2{11, 12}}, {Vec2{0, 0}, Vec2{0.5f, 0}, Vec2{0, 1}, Vec2{0.5f, 1}}, kRed, kSpriteValues);
            return batch;
        }

        /// A painter in an open pass of a recording device
        struct Painting {
            Painting() {
                BeginPass();
            }

            void BeginPass(uint32_t width = kWidth, uint32_t height = kHeight, bool srgb = true) {
                device->BeginPass(PassDesc{});
                painter.NewPass(width, height, srgb);
            }

            /// The kinds of the commands the draw of @p batch recorded
            Vector<GpuCommandKind> Draw(const RenderBatch& batch, const Optional<Rect>& clip = {}) {
                const size_t before = device->commands.size();
                painter.Draw(*renderer, *device, batch, clip);
                Vector<GpuCommandKind> kinds;
                for (size_t i = before; i < device->commands.size(); ++i) {
                    kinds.push_back(device->commands[i].kind);
                }
                return kinds;
            }

            IntrusivePtr<RecordingRenderer> renderer = New<RecordingRenderer>();
            IntrusivePtr<RecordingGpuDevice> device = New<RecordingGpuDevice>();
            GpuPainter2D painter;
        };

        using Kinds = Vector<GpuCommandKind>;

        void ExpectRect(const Rect& rect, float x, float y, float w, float h) {
            EXPECT_EQ(rect.x, x);
            EXPECT_EQ(rect.y, y);
            EXPECT_EQ(rect.w, w);
            EXPECT_EQ(rect.h, h);
        }

        /// Takes every call and does nothing, without a record to grow: what the painter itself allocates is all there is to count
        class QuietGpuDevice : public IGpuDevice {
        public:
            IntrusivePtr<IGpuBuffer> CreateBuffer(const BufferDesc&, Span<const std::byte>) override {
                return {};
            }
            std::expected<IntrusivePtr<IGpuPipeline>, String> CreatePipeline(const PipelineDesc& desc) override {
                return IntrusivePtr<IGpuPipeline>(New<RecordedGpuPipeline>(desc));
            }
            IntrusivePtr<IGpuDepthTexture> CreateDepthTexture(uint32_t, uint32_t) override {
                return {};
            }
            bool SupportsColorFormat(ColorFormat format) const override {
                return format == ColorFormat::Output;
            }
            void BeginPass(const PassDesc&) override {}
            void EndPass() override {}
            void SetPipeline(IGpuPipeline&) override {}
            void SetVertexBuffer(IGpuBuffer&) override {}
            void SetIndexBuffer(IGpuBuffer&, IndexType) override {}
            void SetFrameGeometry(Span<const std::byte>, Span<const uint32_t>) override {}
            using IGpuDevice::SetTexture;
            void SetTexture(uint32_t, ITexture&, const TextureSampling&) override {}
            uint32_t GetMaxAnisotropy() const override {
                return 1;
            }
            void SetDepthTexture(uint32_t, IGpuDepthTexture&) override {}
            void SetTargetTexture(uint32_t, IRenderTarget&) override {}
            GpuFrameInstances AddFrameInstances(Span<const std::byte>, uint32_t) override {
                return {};
            }
            void SetFrameInstances(const GpuFrameInstances&, uint32_t) override {}
            void SetInstanceBuffer(IGpuBuffer&, uint32_t, uint32_t) override {}
            GpuFrameStorage AddFrameStorage(Span<const std::byte>, uint32_t) override {
                return {};
            }
            void SetFrameStorage(const GpuFrameStorage&) override {}
            void SetConstants(ConstantsSlot, Span<const std::byte>) override {}
            void SetViewport(const Rect&) override {}
            void SetScissor(const Rect&) override {}
            void DrawIndexedInstanced(uint32_t, uint32_t, int32_t, uint32_t) override {
                ++draws;
            }

            uint32_t draws = 0;
        };

        /// A device that makes no pipeline
        class RefusingGpuDevice : public RecordingGpuDevice {
        public:
            std::expected<IntrusivePtr<IGpuPipeline>, String> CreatePipeline(const PipelineDesc&) override {
                ++asked;
                return std::unexpected(String("refused"));
            }

            uint32_t asked = 0;
        };

    }  // namespace

    TEST(GpuPainter2DTest, ABatchIsOneDrawAndOnlyWhatChangedIsBoundAgain) {
        Painting painting;
        const IntrusivePtr<ITexture> texture = MakeTexture(*painting.renderer, 4, 4);
        using enum GpuCommandKind;

        EXPECT_EQ(painting.Draw(MakeBatch({})), (Kinds{SetPipeline, SetConstants, SetTexture, SetScissor, SetFrameGeometry, DrawIndexed}));
        EXPECT_EQ(painting.Draw(MakeBatch({})), (Kinds{SetFrameGeometry, DrawIndexed}));
        EXPECT_EQ(painting.Draw(MakeBatch(texture)), (Kinds{SetTexture, SetFrameGeometry, DrawIndexed}));
        EXPECT_EQ(painting.Draw(MakeBatch(texture, BlendMode::Add)), (Kinds{SetPipeline, SetConstants, SetFrameGeometry, DrawIndexed}));
        EXPECT_EQ(painting.Draw(MakeBatch(texture, BlendMode::Add), Rect{0, 0, 20, 20}), (Kinds{SetScissor, SetFrameGeometry, DrawIndexed}));
        EXPECT_EQ(painting.Draw(MakeBatch(texture, BlendMode::Add), Rect{0, 0, 20, 20}), (Kinds{SetFrameGeometry, DrawIndexed}));
        EXPECT_EQ(painting.Draw(MakeBatch(texture, BlendMode::Add)), (Kinds{SetScissor, SetFrameGeometry, DrawIndexed}));

        // Another pass has nothing bound
        painting.device->EndPass();
        painting.BeginPass();
        EXPECT_EQ(painting.Draw(MakeBatch(texture, BlendMode::Add)), (Kinds{SetPipeline, SetConstants, SetTexture, SetScissor, SetFrameGeometry, DrawIndexed}));
        EXPECT_TRUE(painting.device->errors.empty()) << painting.device->errors.front().c_str();
    }

    TEST(GpuPainter2DTest, ADrawReadsTheTrianglesOfTheBatchAndTheConstantsOfThePassWithoutAnyDepth) {
        Painting painting;
        const IntrusivePtr<ITexture> texture = MakeTexture(*painting.renderer, 4, 4);
        RenderBatch batch = MakeBatch(texture, BlendMode::Multiply);
        batch.AddQuad({Vec2{20, 2}, Vec2{30, 2}, Vec2{20, 12}, Vec2{30, 12}}, {Vec2{0, 0}, Vec2{1, 0}, Vec2{0, 1}, Vec2{1, 1}}, kRed);
        painting.Draw(batch);

        ASSERT_EQ(painting.device->draws.size(), 1u);
        const RecordedDraw& draw = painting.device->draws[0];
        EXPECT_EQ(draw.indexCount, batch.indices.size());
        ASSERT_EQ(draw.frameVertices.size(), batch.vertices.size() * sizeof(GeometryVertex));
        EXPECT_EQ(std::memcmp(draw.frameVertices.data(), batch.vertices.data(), draw.frameVertices.size()), 0);
        EXPECT_EQ(draw.frameIndices, (Vector<uint32_t>(batch.indices.begin(), batch.indices.end())));
        EXPECT_EQ(draw.textures[0], texture.Get());
        EXPECT_TRUE(draw.constants[static_cast<size_t>(ConstantsSlot::Draw)].empty());

        const PipelineDesc& desc = draw.pipeline->GetDesc();
        EXPECT_EQ(desc.blend, BlendMode::Multiply);
        EXPECT_FALSE(desc.depthTest);
        EXPECT_FALSE(desc.depthWrite);
        EXPECT_EQ(desc.depthFormat, DepthFormat::None);
        EXPECT_EQ(desc.drawConstantsSize, 0u);
        EXPECT_EQ(painting.device->depthTexturesCreated, 0u);
    }

    TEST(GpuPainter2DTest, TheConstantsMapOutputPixelsFromTheTopLeftOntoClipSpaceAndSayWhetherTheTargetIsSrgb) {
        const Draw2DConstants constants = GpuPainter2D::MakeConstants(kWidth, kHeight, true);
        const Vec4 topLeft = constants.projection * Vec4{0.0f, 0.0f, 0.0f, 1.0f};
        const Vec4 bottomRight = constants.projection * Vec4{kWidth, kHeight, 0.0f, 1.0f};
        EXPECT_FLOAT_EQ(topLeft.x, -1.0f);
        EXPECT_FLOAT_EQ(topLeft.y, 1.0f);
        EXPECT_FLOAT_EQ(bottomRight.x, 1.0f);
        EXPECT_FLOAT_EQ(bottomRight.y, -1.0f);
        EXPECT_GE(topLeft.z, 0.0f);
        EXPECT_LE(topLeft.z, 1.0f);
        EXPECT_EQ(constants.options.x, 1.0f);
        EXPECT_EQ(GpuPainter2D::MakeConstants(kWidth, kHeight, false).options.x, 0.0f);

        // What a pass was told is what its draws read
        Painting painting;
        painting.device->EndPass();
        painting.BeginPass(64, 32, false);
        painting.Draw(MakeBatch({}));
        ASSERT_EQ(painting.device->draws.size(), 1u);
        const auto seen = painting.device->draws[0].ConstantsAs<Draw2DConstants>(ConstantsSlot::Frame);
        const Vec4 corner = seen.projection * Vec4{64.0f, 32.0f, 0.0f, 1.0f};
        EXPECT_FLOAT_EQ(corner.x, 1.0f);
        EXPECT_FLOAT_EQ(corner.y, -1.0f);
        EXPECT_EQ(seen.options.x, 0.0f);
    }

    TEST(GpuPainter2DTest, TheClipIsCutToTheTargetAndOneThatLeavesNothingDrawsNothing) {
        Painting painting;
        EXPECT_TRUE(painting.Draw(MakeBatch({}), Rect{static_cast<float>(kWidth), 0, 10, 10}).empty());
        EXPECT_TRUE(painting.Draw(MakeBatch({}), Rect{10, 10, 0, 0}).empty());
        EXPECT_TRUE(painting.Draw(RenderBatch{}).empty());

        painting.Draw(MakeBatch({}), Rect{-5.0f, 90.0f, 20.0f, 50.0f});
        ASSERT_EQ(painting.device->draws.size(), 1u);
        ExpectRect(painting.device->draws[0].scissor, 0.0f, 90.0f, 15.0f, 10.0f);
        painting.Draw(MakeBatch({}));
        ASSERT_EQ(painting.device->draws.size(), 2u);
        ExpectRect(painting.device->draws[1].scissor, 0.0f, 0.0f, kWidth, kHeight);
    }

    TEST(GpuPainter2DTest, KeepsAPipelinePerBlendModeAndOneWhiteTextureForADeviceUntilReset) {
        Painting painting;
        for (int pass = 0; pass < 2; ++pass) {
            painting.Draw(MakeBatch({}));
            painting.Draw(MakeBatch({}, BlendMode::Add));
            painting.Draw(MakeBatch({}));
        }
        EXPECT_EQ(painting.device->pipelinesCreated, 2u);
        EXPECT_EQ(painting.renderer->texturesCreated, 1u);

        painting.painter.Reset();
        painting.painter.NewPass(kWidth, kHeight, true);
        painting.Draw(MakeBatch({}));
        EXPECT_EQ(painting.device->pipelinesCreated, 3u);
        EXPECT_EQ(painting.renderer->texturesCreated, 2u);

        const IntrusivePtr<RecordingGpuDevice> other = New<RecordingGpuDevice>();
        other->BeginPass(PassDesc{});
        painting.painter.NewPass(kWidth, kHeight, true);
        painting.painter.Draw(*painting.renderer, *other, MakeBatch({}), {});
        EXPECT_EQ(other->pipelinesCreated, 1u);
        EXPECT_EQ(other->draws.size(), 1u);
        EXPECT_TRUE(other->errors.empty()) << other->errors.front().c_str();
    }

    TEST(GpuPainter2DTest, ARefusedPipelineIsAskedForOnceAndItsDrawsAreDropped) {
        const IntrusivePtr<RecordingRenderer> renderer = New<RecordingRenderer>();
        const IntrusivePtr<RefusingGpuDevice> device = New<RefusingGpuDevice>();
        GpuPainter2D painter;
        device->BeginPass(PassDesc{});
        painter.NewPass(kWidth, kHeight, true);
        painter.Draw(*renderer, *device, MakeBatch({}), {});
        painter.Draw(*renderer, *device, MakeBatch({}), {});

        EXPECT_EQ(device->asked, 1u);
        EXPECT_EQ(device->commands.size(), 1u);  // the BeginPass alone
    }

    TEST(GpuPainter2DTest, ASteadyFrameAllocatesNothing) {
        const IntrusivePtr<RecordingRenderer> renderer = New<RecordingRenderer>();
        const IntrusivePtr<QuietGpuDevice> device = New<QuietGpuDevice>();
        const IntrusivePtr<ITexture> texture = MakeTexture(*renderer, 4, 4);
        const RenderBatch plain = MakeBatch({});
        const RenderBatch textured = MakeBatch(texture, BlendMode::Add);
        EngineEnvironment::EnsureCoreServices();
        CoreManager::GetShaderLibrary().Add(MakeCookedSprite(kSpriteShader, kSpriteBlockBytes));
        const RenderBatch shaded = MakeMaterialBatch(MakeSpriteMaterial(), texture);
        GpuPainter2D painter;
        const auto frame = [&] {
            painter.NewPass(kWidth, kHeight, true);
            painter.Draw(*renderer, *device, plain, {});
            painter.Draw(*renderer, *device, textured, Rect{0, 0, 20, 20});
            painter.Draw(*renderer, *device, plain, {});
            painter.Draw(*renderer, *device, shaded, {});
        };
        frame();
        ExpectNoAllocations(frame);
        EXPECT_EQ(device->draws, 8u);
        CoreManager::GetShaderLibrary().Refresh();
    }

    /// The library is the program's: what a test put there goes with it
    class GpuPainter2DMaterialTest : public ::testing::Test {
    protected:
        void SetUp() override {
            EngineEnvironment::EnsureCoreServices();
            CoreManager::GetShaderLibrary().Add(MakeCookedSprite(kSpriteShader, kSpriteBlockBytes));
        }

        void TearDown() override {
            CoreManager::GetShaderLibrary().Refresh();
        }
    };

    TEST_F(GpuPainter2DMaterialTest, AMaterialBatchIsDrawnWithItsShaderItsTexturesAndItsValuesAsTheyAreNow) {
        Painting painting;
        const IntrusivePtr<ITexture> texture = MakeTexture(*painting.renderer, 4, 4);
        const IntrusivePtr<ITexture> pattern = MakeTexture(*painting.renderer, 2, 2);
        const IntrusivePtr<MaterialResource> material = MakeSpriteMaterial();
        material->SetTexture("pattern"_intern, pattern);
        const RenderBatch batch = MakeMaterialBatch(material, texture, BlendMode::Add);
        using enum GpuCommandKind;

        EXPECT_EQ(painting.Draw(batch), (Kinds{SetPipeline, SetConstants, SetConstants, SetTexture, SetTexture, SetScissor, SetFrameGeometry, DrawIndexed}));
        EXPECT_TRUE(material->SetParameter("color"_intern, {0.0f, 1.0f, 0.0f, 1.0f}));
        EXPECT_EQ(painting.Draw(batch), (Kinds{SetConstants, SetFrameGeometry, DrawIndexed}));

        ASSERT_EQ(painting.device->draws.size(), 2u);
        const RecordedDraw& draw = painting.device->draws[1];
        const PipelineDesc& desc = draw.pipeline->GetDesc();
        EXPECT_EQ(desc.shader.ToStringView(), kSpriteShader);
        EXPECT_EQ(desc.blend, BlendMode::Add);
        EXPECT_EQ(draw.textures[0], texture.Get());
        EXPECT_EQ(draw.textures[1], pattern.Get());
        const Span<const uint8_t> values = material->GetConstants();
        const Vector<std::byte>& block = draw.constants[static_cast<size_t>(ConstantsSlot::Draw)];
        ASSERT_EQ(block.size(), values.size());
        EXPECT_EQ(std::memcmp(block.data(), values.data(), block.size()), 0);
        EXPECT_NE(block, painting.device->draws[0].constants[static_cast<size_t>(ConstantsSlot::Draw)]) << "the parameter changed between the two";

        ASSERT_EQ(draw.frameVertices.size(), batch.vertices.size() * sizeof(SpriteGpuVertex));
        ASSERT_EQ(desc.vertexLayout.stride, sizeof(SpriteGpuVertex));
        for (size_t i = 0; i < batch.vertices.size(); ++i) {
            SpriteGpuVertex seen{};
            std::memcpy(&seen, draw.frameVertices.data() + i * sizeof(SpriteGpuVertex), sizeof(seen));
            EXPECT_EQ(std::memcmp(&seen.vertex, &batch.vertices[i], sizeof(GeometryVertex)), 0) << i;
            EXPECT_EQ(seen.data.bounds.z, 0.5f) << i;
            EXPECT_EQ(seen.data.values.y, kSpriteValues.y) << i;
        }
        EXPECT_TRUE(painting.device->errors.empty()) << painting.device->errors.front().c_str();
    }

    TEST_F(GpuPainter2DMaterialTest, PlainAndMaterialBatchesOfOnePassEachBindWhatTheyRead) {
        Painting painting;
        const RenderBatch plain = MakeBatch({});
        const RenderBatch shaded = MakeMaterialBatch(MakeSpriteMaterial(), {});
        using enum GpuCommandKind;

        painting.Draw(plain);
        // A texture the material does not name is the white one, which this batch without a texture has in slot 0 already
        EXPECT_EQ(painting.Draw(shaded), (Kinds{SetPipeline, SetConstants, SetConstants, SetTexture, SetFrameGeometry, DrawIndexed}));
        EXPECT_EQ(painting.Draw(plain), (Kinds{SetPipeline, SetConstants, SetFrameGeometry, DrawIndexed}));
        EXPECT_EQ(painting.Draw(shaded), (Kinds{SetPipeline, SetConstants, SetConstants, SetFrameGeometry, DrawIndexed}));

        ASSERT_EQ(painting.device->draws.size(), 4u);
        EXPECT_EQ(painting.device->draws[1].textures[1], painting.device->draws[0].textures[0]);
        EXPECT_EQ(painting.device->draws[2].frameVertices.size(), plain.vertices.size() * sizeof(GeometryVertex));
        EXPECT_EQ(painting.device->pipelinesCreated, 2u);
        EXPECT_TRUE(painting.device->errors.empty()) << painting.device->errors.front().c_str();
    }

    TEST_F(GpuPainter2DMaterialTest, AMaterialThatCannotDrawLeavesItsBatchPlain) {
        Painting painting;
        painting.device->refusePipeline = [](const PipelineDesc& desc) { return desc.shader != ShaderIds::draw2D; };
        const IntrusivePtr<MaterialResource> material = MakeSpriteMaterial();
        const RenderBatch batch = MakeMaterialBatch(material, {});

        LogRecorder log;
        painting.Draw(batch);
        painting.Draw(batch);
        LogEvent::Flush();
        EXPECT_EQ(painting.device->pipelinesRefused, 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {kSpriteShader, "refused"}), 1u);

        // No sprite material any more by the time the batch is submitted
        painting.device->refusePipeline = {};
        material->Reload(MaterialAsset{});
        painting.Draw(batch);

        ASSERT_EQ(painting.device->draws.size(), 3u);
        for (const RecordedDraw& draw : painting.device->draws) {
            EXPECT_EQ(draw.pipeline->GetDesc().shader, ShaderIds::draw2D);
            EXPECT_EQ(draw.frameVertices.size(), batch.vertices.size() * sizeof(GeometryVertex));
        }
        EXPECT_TRUE(painting.device->errors.empty()) << painting.device->errors.front().c_str();
    }

}  // namespace BECore::Tests
