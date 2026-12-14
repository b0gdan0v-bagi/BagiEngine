#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/Gpu/GpuPainter2D.h>
#include <BECore/Renderer/Material/MaterialResource.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kSpriteShader = "MaterialBatchSprite";
        constexpr size_t kQuadVertices = 4;
        constexpr int kWarmFrames = 3;
        constexpr int kSpritesPerFrame = 40;

        /// A sprite shader as the library has it after a build; no tool is needed to say what it declares
        void AddSpriteShader() {
            CompiledShader shader;
            shader.name = String(kSpriteShader);
            shader.reflection.frameConstantsSize = sizeof(Draw2DConstants);
            shader.reflection.vertexLocations = {kDraw2DPositionLocation, kDraw2DColorLocation, kDraw2DUvLocation, kSprite2DBoundsLocation, kSprite2DValuesLocation};
            shader.reflection.textureSlots = 1;
            shader.reflection.textureNames = {String("sprite")};
            CoreManager::GetShaderLibrary().Add(std::move(shader));
        }

        IntrusivePtr<MaterialResource> MakeSpriteMaterial(PoolString path, BlendMode blend = BlendMode::Alpha) {
            MaterialAsset asset;
            asset.shader = PoolString::Intern(kSpriteShader);
            asset.blend = blend;
            return MaterialResource::Create(path, asset);
        }

        /// Keeps the form of a quad made at once that a backend has when it brings none of its own
        class DefaultQuadRenderer : public RecordingRenderer {
        protected:
            void DrawQuadNow(const RenderQuad& quad) override {
                IRenderer::DrawQuadNow(quad);
            }
        };

        const Array<GeometryVertex, 3> kTriangle{GeometryVertex{0, 0, Color{}, 0.25f, 0.75f}, GeometryVertex{8, 0, Color{}, 0.75f, 0.25f}, GeometryVertex{0, 8, Color{}, 0.5f, 1.0f}};
        const Array<int, 3> kTriangleIndices{0, 1, 2};
        const Vec4 kTriangleBounds{0.25f, 0.25f, 0.75f, 1.0f};

    }  // namespace

    class RendererMaterialBatchTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            AddSpriteShader();
            Use(New<RecordingRenderer>());
            first = MakeSpriteMaterial("first.material.xml"_intern);
            second = MakeSpriteMaterial("second.material.xml"_intern);
        }

        /// Draws go to @p with from here on: batching, and drawing materials
        void Use(IntrusivePtr<RecordingRenderer> with) {
            renderer = std::move(with);
            renderer->SetBatchingEnabled(true);
            renderer->canDrawMaterials = true;
            texture = MakeTexture(*renderer, 4, 4);
        }

        void Draw(ITexture& picture, float x = 0.0f) const {
            renderer->DrawTexture(picture, nullptr, x, 0.0f, 10.0f, 10.0f);
        }

        void Draw(MaterialResource* material, const Vec4& values = {}) const {
            const ScopedDrawMaterial scope(*renderer, material, values);
            Draw(*texture);
        }

        void DrawTriangle() const {
            renderer->DrawGeometry(texture.Get(), kTriangle, kTriangleIndices, 0.0f, 0.0f);
        }

        IntrusivePtr<RecordingRenderer> renderer;
        IntrusivePtr<ITexture> texture;
        IntrusivePtr<MaterialResource> first;
        IntrusivePtr<MaterialResource> second;
    };

    TEST_F(RendererMaterialBatchTest, SpritesOfOneMaterialAreOneSubmissionWhateverTheirValues) {
        constexpr size_t kSprites = 3;
        for (size_t i = 0; i < kSprites; ++i) {
            Draw(first.Get(), Vec4{static_cast<float>(i), 0.0f, 0.0f, 0.0f});
        }
        renderer->Flush();

        ASSERT_EQ(renderer->calls.size(), 1u);
        const DrawCall& call = renderer->calls[0];
        EXPECT_EQ(call.material, first.Get());
        ASSERT_EQ(call.data.size(), call.vertices.size());
        ASSERT_EQ(call.data.size(), kSprites * kQuadVertices);
        for (size_t i = 0; i < call.data.size(); ++i) {
            EXPECT_EQ(call.data[i].values.x, static_cast<float>(i / kQuadVertices)) << i;
        }
        const RenderCounters counters = renderer->TakeRenderCounters();
        EXPECT_EQ(counters.primitives, kSprites);
        EXPECT_EQ(counters.drawCalls, 1u);
    }

    TEST_F(RendererMaterialBatchTest, AnotherMaterialEndsTheBatchUnderMaterialAfterTheTextureAndBeforeTheBlend) {
        const IntrusivePtr<ITexture> other = MakeTexture(*renderer, 4, 4);
        Draw(*texture);
        Draw(first.Get());
        Draw(first.Get());
        Draw(second.Get());
        Draw(*texture);
        {
            const ScopedDrawMaterial scope(*renderer, first.Get());
            Draw(*other);
            const ScopedBlendMode add(*renderer, BlendMode::Add);
            Draw(*other);
        }
        renderer->Flush();

        Vector<const MaterialResource*> materials;
        for (const DrawCall& call : renderer->calls) {
            materials.push_back(call.material);
            EXPECT_EQ(call.data.size(), call.material != nullptr ? call.vertices.size() : 0u);
        }
        EXPECT_EQ(materials, (Vector<const MaterialResource*>{nullptr, first.Get(), second.Get(), nullptr, first.Get(), first.Get()}));
        const RenderCounters counters = renderer->TakeRenderCounters();
        EXPECT_EQ(counters.GetBatchBreaks(BatchBreak::Material), 3u);
        EXPECT_EQ(counters.GetBatchBreaks(BatchBreak::Texture), 1u);
        EXPECT_EQ(counters.GetBatchBreaks(BatchBreak::Blend), 1u);
    }

    TEST_F(RendererMaterialBatchTest, TheBlendModeOfAMaterialWinsUnlessItIsAlpha) {
        const IntrusivePtr<MaterialResource> adding = MakeSpriteMaterial("adding.material.xml"_intern, BlendMode::Add);
        const ScopedBlendMode multiply(*renderer, BlendMode::Multiply);
        Draw(first.Get());
        Draw(adding.Get());
        Draw(*texture);
        renderer->Flush();

        ASSERT_EQ(renderer->calls.size(), 3u);
        EXPECT_EQ(renderer->calls[0].blend, BlendMode::Multiply);
        EXPECT_EQ(renderer->calls[1].blend, BlendMode::Add);
        EXPECT_EQ(renderer->calls[2].blend, BlendMode::Multiply);
    }

    TEST_F(RendererMaterialBatchTest, EveryVertexSaysTheUvBoundsOfItsOwnPrimitiveFlippedOrNot) {
        const ScopedDrawMaterial scope(*renderer, first.Get());
        const Rect topRightQuarter{2.0f, 0.0f, 2.0f, 2.0f};
        renderer->DrawTransformedTexture(*texture, &topRightQuarter, 0.0f, 0.0f, 10.0f, 10.0f, Color{}, DrawTransform{.flipX = true, .flipY = true});
        DrawTriangle();
        renderer->Flush();

        ASSERT_EQ(renderer->calls.size(), 1u);
        const DrawCall& call = renderer->calls[0];
        ASSERT_EQ(call.data.size(), kQuadVertices + kTriangle.size());
        for (size_t i = 0; i < call.data.size(); ++i) {
            EXPECT_EQ(call.data[i].bounds, i < kQuadVertices ? (Vec4{0.5f, 0.0f, 1.0f, 0.5f}) : kTriangleBounds) << i;
        }
    }

    TEST_F(RendererMaterialBatchTest, ADrawMadeAtOnceCarriesTheMaterialAndItsDataToo) {
        Use(New<DefaultQuadRenderer>());
        renderer->SetBatchingEnabled(false);
        const Vec4 values{1.0f, 2.0f, 3.0f, 4.0f};
        {
            const ScopedDrawMaterial scope(*renderer, first.Get(), values);
            Draw(*texture);
            DrawTriangle();
        }

        ASSERT_EQ(renderer->calls.size(), 2u);
        for (const DrawCall& call : renderer->calls) {
            EXPECT_EQ(call.material, first.Get());
            ASSERT_EQ(call.data.size(), call.vertices.size());
            EXPECT_EQ(Back(call.data).values, values);
        }
        EXPECT_EQ(renderer->calls[1].data[0].bounds, kTriangleBounds);
    }

    TEST_F(RendererMaterialBatchTest, WhatCannotBeDrawnWithItsMaterialIsDrawnAndBatchedAsWithoutOne) {
        MaterialAsset lit;
        const IntrusivePtr<MaterialResource> surface = MaterialResource::Create("surface.material.xml"_intern, lit);
        const IntrusivePtr<MaterialResource> adding = MakeSpriteMaterial("adding.material.xml"_intern, BlendMode::Add);
        const auto draw = [&](MaterialResource* one, MaterialResource* other) {
            renderer->ClearCalls();
            (void)renderer->TakeRenderCounters();
            Draw(*texture);
            Draw(one);
            Draw(other);
            Draw(*texture);
            renderer->Flush();
            ASSERT_EQ(renderer->calls.size(), 1u);
            EXPECT_EQ(renderer->calls[0].material, nullptr);
            EXPECT_EQ(renderer->calls[0].blend, BlendMode::Alpha);
            EXPECT_TRUE(renderer->calls[0].data.empty());
            EXPECT_EQ(renderer->PeekRenderCounters().drawCalls, 1u);
        };
        // No sprite material
        draw(surface.Get(), nullptr);
        // A backend that draws none, whatever the material says
        renderer->canDrawMaterials = false;
        draw(first.Get(), adding.Get());
    }

    TEST_F(RendererMaterialBatchTest, AScopePutsTheMaterialAndItsValuesBackAsItFoundThem) {
        const Vec4 outer{1.0f, 0.0f, 0.0f, 0.0f};
        const Vec4 inner{2.0f, 0.0f, 0.0f, 0.0f};
        {
            const ScopedDrawMaterial one(*renderer, first.Get(), outer);
            {
                const ScopedDrawMaterial other(*renderer, second.Get(), inner);
                EXPECT_EQ(renderer->GetDrawMaterial().resource, second.Get());
                const ScopedDrawMaterial plain(*renderer, nullptr);
                EXPECT_EQ(renderer->GetDrawMaterial().resource, nullptr);
            }
            EXPECT_EQ(renderer->GetDrawMaterial().resource, first.Get());
            EXPECT_EQ(renderer->GetDrawMaterial().values, outer);
        }
        EXPECT_EQ(renderer->GetDrawMaterial().resource, nullptr);
    }

    TEST_F(RendererMaterialBatchTest, AWarmFrameOfMaterialsAllocatesNothing) {
        const auto frame = [&] {
            renderer->ClearCalls();
            for (int i = 0; i < kSpritesPerFrame; ++i) {
                Draw(i % 8 < 4 ? first.Get() : second.Get(), Vec4{static_cast<float>(i), 0.0f, 0.0f, 0.0f});
            }
            const ScopedDrawMaterial scope(*renderer, first.Get());
            DrawTriangle();
            renderer->Flush();
        };
        for (int i = 0; i < kWarmFrames; ++i) {
            frame();
        }
        ExpectNoAllocations(frame);
    }

}  // namespace BECore::Tests
