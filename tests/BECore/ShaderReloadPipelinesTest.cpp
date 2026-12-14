#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/Gpu/GpuPainter2D.h>
#include <BECore/Renderer/Material/MaterialResource.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/RenderBatch.h>
#include <BECore/ShaderTestSupport.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kOutputSide = 64;
        constexpr uint32_t kBlockBytes = 32;
        constexpr uint32_t kWiderBlockBytes = 48;

        ShaderLibrary& Library() {
            return CoreManager::GetShaderLibrary();
        }

        /// A newer build of a shader of the engine, whose pipelines the recording device takes without asking the library
        void ReplaceEngineShader(StringView name) {
            Library().Replace(MakeCooked(name, 64));
        }

        /// A surface shader as its reflection would say it
        CompiledShader MakeSurface(StringView name, Vector<String> textures, uint32_t blockBytes = kBlockBytes, bool shadowed = false) {
            CompiledShader shader = MakeCooked(name, static_cast<uint32_t>(shadowed ? sizeof(ShadowedFrameConstants) : sizeof(FrameConstants)));
            shader.reflection.drawConstantsSize = blockBytes;
            shader.reflection.vertexLocations = {0, 1, 2, 3, 4, 5, 6, 7, 8};
            shader.reflection.textureSlots = static_cast<uint32_t>(textures.size());
            shader.reflection.textureNames = std::move(textures);
            return shader;
        }

        /// The library is the program's: what a test put there goes with it
        class ShaderReloadPipelinesTest : public ::testing::Test {
        protected:
            void SetUp() override {
                EngineEnvironment::EnsureCoreServices();
                renderer.width = static_cast<float>(kOutputSide);
                renderer.height = static_cast<float>(kOutputSide);
                renderer.SetGpuDevice(device);
                cube = Mesh::Create(*device, MakeUnitCube());
            }

            void TearDown() override {
                Library().Refresh();
            }

            /// The pipeline the painter drew a quad of @p blend and @p material with, null when it was dropped
            const IGpuPipeline* Paint(BlendMode blend, const IntrusivePtr<MaterialResource>& material = {}) {
                RenderBatch batch;
                batch.blend = blend;
                batch.material = material;
                batch.AddQuad({Vec2{1, 2}, Vec2{11, 2}, Vec2{1, 12}, Vec2{11, 12}}, {Vec2{0, 0}, Vec2{1, 0}, Vec2{0, 1}, Vec2{1, 1}}, Color{255, 0, 0, 255});
                const size_t before = device->draws.size();
                device->BeginPass(PassDesc{});
                painter.NewPass(kOutputSide, kOutputSide, true);
                painter.Draw(renderer, *device, batch, {});
                device->EndPass();
                return device->draws.size() > before ? device->draws.back().pipeline : nullptr;
            }

            void Add(const Material& material) {
                scene.instances.push_back(MeshInstance{cube.Get(), material, Mat4::Identity()});
            }

            Material SurfaceOf(const IntrusivePtr<MaterialResource>& material) {
                materials.push_back(material);
                Material surface;
                material->Apply(surface);
                return surface;
            }

            static IntrusivePtr<MaterialResource> MakeMaterial(StringView shader) {
                MaterialAsset asset;
                asset.shader = PoolString::Intern(shader);
                return MaterialResource::Create("reload.material.xml"_intern, std::move(asset));
            }

            /// Renders the scene and gives the draws of its passes, the shadow map's first
            const Vector<RecordedDraw>& Render() {
                device->draws.clear();
                const std::expected<void, String> rendered = renderer3D.Render(renderer, scene, PassDesc{});
                EXPECT_TRUE(rendered.has_value()) << (rendered ? "" : rendered.error().c_str());
                EXPECT_TRUE(device->errors.empty()) << (device->errors.empty() ? "" : device->errors.front().c_str());
                return device->draws;
            }

            static StringView ShaderOf(const RecordedDraw& draw) {
                return draw.pipeline->GetDesc().shader.ToStringView();
            }

            IntrusivePtr<RecordingGpuDevice> device = New<RecordingGpuDevice>();
            RecordingRenderer renderer;
            GpuPainter2D painter;
            Renderer3D renderer3D;
            IntrusivePtr<Mesh> cube;
            Scene3D scene;
            Vector<IntrusivePtr<MaterialResource>> materials;
        };

    }  // namespace

    TEST_F(ShaderReloadPipelinesTest, ThePainterMakesThePipelinesOfAReplacedShaderAnewAtTheNextDraw) {
        const IGpuPipeline* const alpha = Paint(BlendMode::Alpha);
        Paint(BlendMode::Add);
        ASSERT_EQ(device->pipelinesCreated, 2u);

        ReplaceEngineShader("Lit3DInstanced");
        EXPECT_EQ(Paint(BlendMode::Alpha), alpha);
        EXPECT_EQ(device->pipelinesCreated, 2u);

        ReplaceEngineShader("Draw2D");
        const IGpuPipeline* const remade = Paint(BlendMode::Alpha);

        ASSERT_NE(remade, nullptr);
        EXPECT_NE(remade, alpha);
        EXPECT_EQ(device->pipelinesCreated, 4u);
        EXPECT_EQ(remade->GetDesc().blend, BlendMode::Alpha);
        EXPECT_TRUE(device->errors.empty()) << (device->errors.empty() ? "" : device->errors.front().c_str());
    }

    TEST_F(ShaderReloadPipelinesTest, ThePainterKeepsAPipelineTheDeviceWillNotRemakeAndTriesAFailedOneAgain) {
        const IGpuPipeline* const alpha = Paint(BlendMode::Alpha);
        device->refusePipeline = [](const PipelineDesc&) { return true; };
        EXPECT_EQ(Paint(BlendMode::Add), nullptr);
        EXPECT_EQ(Paint(BlendMode::Add), nullptr);
        ASSERT_EQ(device->pipelinesRefused, 1u);

        ReplaceEngineShader("Draw2D");

        EXPECT_EQ(Paint(BlendMode::Alpha), alpha);
        EXPECT_EQ(Paint(BlendMode::Alpha), alpha);
        EXPECT_EQ(device->pipelinesRefused, 2u) << "the refusal of the new one is asked for once";
        EXPECT_EQ(Paint(BlendMode::Add), nullptr);
        EXPECT_EQ(device->pipelinesRefused, 3u);

        device->refusePipeline = {};
        ReplaceEngineShader("Lit3DInstanced");
        EXPECT_NE(Paint(BlendMode::Add), nullptr) << "any replacement may have cured a failure";
    }

    TEST_F(ShaderReloadPipelinesTest, ThePainterFollowsTheShaderOfASpriteMaterial) {
        Library().Add(MakeCookedSprite("RelSprite", kBlockBytes));
        const IntrusivePtr<MaterialResource> material = MakeMaterial("RelSprite");
        const IGpuPipeline* const old = Paint(BlendMode::Alpha, material);
        ASSERT_NE(old, nullptr);
        ASSERT_EQ(old->GetDesc().shader.ToStringView(), "RelSprite");

        Library().Replace(MakeCookedSprite("RelSprite", kBlockBytes));
        const IGpuPipeline* const remade = Paint(BlendMode::Alpha, material);
        ASSERT_NE(remade, nullptr);
        EXPECT_NE(remade, old);
        EXPECT_EQ(remade->GetDesc().shader.ToStringView(), "RelSprite");

        device->refusePipeline = [](const PipelineDesc&) { return true; };
        Library().Replace(MakeCookedSprite("RelSprite", kBlockBytes));
        EXPECT_EQ(Paint(BlendMode::Alpha, material), remade);
        EXPECT_EQ(Paint(BlendMode::Alpha, material), remade);
        EXPECT_EQ(device->pipelinesRefused, 1u);

        device->refusePipeline = {};
        Library().Replace(MakeCookedSprite("RelSprite", kWiderBlockBytes));
        const IGpuPipeline* const widened = Paint(BlendMode::Alpha, material);
        ASSERT_NE(widened, nullptr);
        EXPECT_EQ(widened->GetDesc().drawConstantsSize, kWiderBlockBytes);
        EXPECT_TRUE(device->errors.empty()) << (device->errors.empty() ? "" : device->errors.front().c_str());
    }

    TEST_F(ShaderReloadPipelinesTest, TheRendererRemakesOnlyThePipelineOfTheReplacedShader) {
        scene.light.shadow = DirectionalShadow{};
        Add(Material{});
        const Vector<RecordedDraw> first = Render();
        ASSERT_EQ(first.size(), 2u);
        ASSERT_EQ(device->pipelinesCreated, 2u);

        ReplaceEngineShader("Lit3DShadowedInstanced");
        const Vector<RecordedDraw> second = Render();

        EXPECT_EQ(device->pipelinesCreated, 3u);
        EXPECT_EQ(At(second, 0).pipeline, At(first, 0).pipeline);
        EXPECT_NE(At(second, 1).pipeline, At(first, 1).pipeline);

        ReplaceEngineShader("ShadowDepth3DInstanced");
        const Vector<RecordedDraw> third = Render();

        EXPECT_EQ(device->pipelinesCreated, 4u);
        EXPECT_NE(At(third, 0).pipeline, At(second, 0).pipeline);
        EXPECT_EQ(At(third, 1).pipeline, At(second, 1).pipeline);
    }

    TEST_F(ShaderReloadPipelinesTest, TheRendererDrawsWithTheOldPipelineWhenTheDeviceRefusesTheNewOne) {
        Add(Material{});
        const IGpuPipeline* const old = At(Render(), 0).pipeline;
        device->refusePipeline = [](const PipelineDesc&) { return true; };

        ReplaceEngineShader("Lit3DInstanced");

        EXPECT_EQ(At(Render(), 0).pipeline, old);
        EXPECT_EQ(At(Render(), 0).pipeline, old);
        EXPECT_EQ(device->pipelinesRefused, 1u);
    }

    TEST_F(ShaderReloadPipelinesTest, AShaderOfAMaterialIsRemadeWithItsTextureNames) {
        Library().Add(MakeSurface("RelSurface", {"baseColor"}));
        const IntrusivePtr<MaterialResource> material = MakeMaterial("RelSurface");
        const IntrusivePtr<ITexture> foam = MakeTexture(renderer, 4, 4);
        material->SetTexture("foam"_intern, foam);
        Add(SurfaceOf(material));
        const IGpuPipeline* const old = At(Render(), 0).pipeline;

        Library().Replace(MakeSurface("RelSurface", {"baseColor", "foam"}));
        const RecordedDraw draw = At(Render(), 0);

        EXPECT_NE(draw.pipeline, old);
        EXPECT_EQ(ShaderOf(draw), "RelSurface");
        EXPECT_EQ(draw.textures[1], foam.Get());
    }

    TEST_F(ShaderReloadPipelinesTest, AMemberOfAFamilyThatAppearsTakesOverFromTheFallback) {
        Library().Add(MakeSurface("RelFamily", {"baseColor"}));
        scene.light.shadow = DirectionalShadow{};
        Add(SurfaceOf(MakeMaterial("RelFamily")));
        ASSERT_EQ(ShaderOf(At(Render(), 1)), "RelFamily");

        Library().Replace(MakeSurface("RelFamilyShadowed", {"baseColor"}, kBlockBytes, true));

        EXPECT_EQ(ShaderOf(At(Render(), 1)), "RelFamilyShadowed");
    }

    TEST_F(ShaderReloadPipelinesTest, AShaderOfAMaterialKeepsItsPipelineWhenTheNewOneIsRefused) {
        Library().Add(MakeSurface("RelKept", {"baseColor"}));
        Add(SurfaceOf(MakeMaterial("RelKept")));
        const IGpuPipeline* const old = At(Render(), 0).pipeline;
        device->refusePipeline = [](const PipelineDesc&) { return true; };

        Library().Replace(MakeSurface("RelKept", {"baseColor"}));

        EXPECT_EQ(At(Render(), 0).pipeline, old);
        EXPECT_EQ(At(Render(), 0).pipeline, old);
        EXPECT_EQ(device->pipelinesRefused, 1u);
    }

    TEST_F(ShaderReloadPipelinesTest, AMaterialShaderTheDeviceRefusedIsTriedAgainAfterAReplacement) {
        Library().Add(MakeSurface("RelRefused", {"baseColor"}));
        Add(SurfaceOf(MakeMaterial("RelRefused")));
        device->refusePipeline = [](const PipelineDesc& desc) { return desc.shader == "RelRefused"_intern; };
        ASSERT_EQ(ShaderOf(At(Render(), 0)), "Lit3DInstanced");
        ASSERT_EQ(ShaderOf(At(Render(), 0)), "Lit3DInstanced");
        ASSERT_EQ(device->pipelinesRefused, 1u);
        device->refusePipeline = {};

        ReplaceEngineShader("Draw2D");

        EXPECT_EQ(ShaderOf(At(Render(), 0)), "RelRefused");
    }

    TEST_F(ShaderReloadPipelinesTest, TheStateOfAMaterialOverTheLitSurfaceFollowsItsShader) {
        MaterialAsset asset;
        asset.cull = CullMode::Front;
        Add(SurfaceOf(MaterialResource::Create("front.material.xml"_intern, std::move(asset))));
        const IGpuPipeline* const old = At(Render(), 0).pipeline;
        ASSERT_NE(old, nullptr);
        ASSERT_EQ(old->GetDesc().cullMode, CullMode::Front);

        ReplaceEngineShader("Lit3DInstanced");
        const IGpuPipeline* const remade = At(Render(), 0).pipeline;

        ASSERT_NE(remade, nullptr);
        EXPECT_NE(remade, old);
        EXPECT_EQ(remade->GetDesc().cullMode, CullMode::Front);
    }

    TEST_F(ShaderReloadPipelinesTest, AShaderWithAnotherDrawBlockIsDrawnByAPipelineOfThatBlock) {
        Library().Add(MakeSurface("RelWidened", {"baseColor"}));
        Add(SurfaceOf(MakeMaterial("RelWidened")));
        Render();

        Library().Replace(MakeSurface("RelWidened", {"baseColor"}, kWiderBlockBytes));
        const RecordedDraw draw = At(Render(), 0);

        EXPECT_EQ(ShaderOf(draw), "RelWidened");
        EXPECT_EQ(draw.pipeline->GetDesc().drawConstantsSize, kWiderBlockBytes);
    }

}  // namespace BECore::Tests
