#include <BECore/Renderer/HdrImage.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/RenderBatch.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kBytesPerPixel = 4;
        constexpr uint32_t kTextureSide = 4;
        constexpr float kHalf = 0.5f;
        constexpr float kTolerance = 0.001f;
        const ViewTransform kView{2.0f, 5.0f, 7.0f};
        const Color kColor{200, 100, 50, 200};
        constexpr uint8_t kFadedAlpha = 100;  // kColor at half opacity

        struct Submitted {
            const ITexture* texture = nullptr;
            BlendMode blend = BlendMode::Alpha;
            Optional<Rect> clip;
            Vector<GeometryVertex> vertices;
            Vector<int> indices;
        };

        /// A backend with nothing but what IRenderer requires of one
        class MinimalRenderer : public IRenderer {
        public:
            bool Initialize(IMainWindow&) override {
                return true;
            }
            void Destroy() override {}
            void BeginFrame(const Color&) override {}
            void EndFrame() override {}
            void Clear(const Color&) override {}
            void Present() override {}
            using IRenderer::CreateTexture;
            IntrusivePtr<ITexture> CreateTexture(const uint8_t* rgba, uint32_t width, uint32_t height, TextureMips mips) override {
                return New<RecordedTexture>(Vector<uint8_t>(rgba, rgba + static_cast<size_t>(width) * height * kBytesPerPixel), width, height, mips);
            }
            IntrusivePtr<IRenderTarget> CreateRenderTarget(uint32_t, uint32_t) override {
                return {};
            }
            void SetRenderTarget(IRenderTarget*) override {}
            void UnsetRenderTarget() override {}
            float GetOutputWidth() const override {
                return 800.0f;
            }
            float GetOutputHeight() const override {
                return 600.0f;
            }

            Vector<Submitted> batches;

        protected:
            void SubmitBatch(const RenderBatch& batch) override {
                batches.push_back(Submitted{batch.texture.Get(), batch.blend, GetClipRect(), batch.vertices, batch.indices});
            }
        };

        IntrusivePtr<MinimalRenderer> MakeMinimal() {
            auto renderer = New<MinimalRenderer>();
            renderer->SetViewTransform(kView);
            renderer->SetOpacity(kHalf);
            return renderer;
        }

        IntrusivePtr<ITexture> MakeSquareTexture(IRenderer& renderer) {
            const Vector<uint8_t> pixels(size_t{kTextureSide} * kTextureSide * kBytesPerPixel, 255);
            return renderer.CreateTexture(pixels.data(), kTextureSide, kTextureSide);
        }

        struct Corner {
            float x;
            float y;
            float u;
            float v;
        };

        void ExpectQuad(const Submitted& batch, const Array<Corner, 4>& corners) {
            ASSERT_EQ(batch.vertices.size(), corners.size());
            for (size_t i = 0; i < corners.size(); ++i) {
                const GeometryVertex& vertex = At(batch.vertices, i);
                EXPECT_NEAR(vertex.x, corners[i].x, kTolerance) << i;
                EXPECT_NEAR(vertex.y, corners[i].y, kTolerance) << i;
                EXPECT_NEAR(vertex.u, corners[i].u, kTolerance) << i;
                EXPECT_NEAR(vertex.v, corners[i].v, kTolerance) << i;
                EXPECT_EQ(vertex.color.r, kColor.r) << i;
                EXPECT_EQ(vertex.color.a, kFadedAlpha) << i << ": the opacity is applied once";
            }
            EXPECT_EQ(batch.indices, (Vector<int>{0, 1, 2, 2, 1, 3}));
        }

        void ExpectOneDraw(MinimalRenderer& renderer, uint64_t triangles, uint32_t textureSwitches) {
            const RenderCounters counters = renderer.TakeRenderCounters();
            EXPECT_EQ(counters.primitives, 1u);
            EXPECT_EQ(counters.drawCalls, 1u);
            EXPECT_EQ(counters.triangles, triangles);
            EXPECT_EQ(counters.textureSwitches, textureSwitches);
            for (const uint32_t breaks : counters.batchBreaks) {
                EXPECT_EQ(breaks, 0u) << "a draw made at once ends no batch";
            }
        }

    }  // namespace

    TEST(RendererMinimumTest, ARectArrivesAsABatchOfItsQuadInOutputPixels) {
        auto renderer = MakeMinimal();
        const ScopedBlendMode add(*renderer, BlendMode::Add);

        renderer->DrawFilledRect(10.0f, 20.0f, 4.0f, 2.0f, kColor);

        ASSERT_EQ(renderer->batches.size(), 1u);
        const Submitted& batch = At(renderer->batches, 0);
        EXPECT_EQ(batch.texture, nullptr);
        EXPECT_EQ(batch.blend, BlendMode::Add);
        ExpectQuad(batch, {Corner{25.0f, 47.0f, 0.0f, 0.0f}, Corner{33.0f, 47.0f, 1.0f, 0.0f}, Corner{25.0f, 51.0f, 0.0f, 1.0f}, Corner{33.0f, 51.0f, 1.0f, 1.0f}});
        ExpectOneDraw(*renderer, 2, 0);
    }

    TEST(RendererMinimumTest, ATextureWithASourceRectArrivesWithItsUvs) {
        auto renderer = MakeMinimal();
        const IntrusivePtr<ITexture> texture = MakeSquareTexture(*renderer);
        const Rect source{1.0f, 2.0f, 2.0f, 1.0f};

        renderer->DrawTexture(*texture, &source, 10.0f, 20.0f, 4.0f, 2.0f, kColor);

        ASSERT_EQ(renderer->batches.size(), 1u);
        EXPECT_EQ(At(renderer->batches, 0).texture, texture.Get());
        EXPECT_EQ(At(renderer->batches, 0).blend, BlendMode::Alpha);
        ExpectQuad(At(renderer->batches, 0), {Corner{25.0f, 47.0f, 0.25f, 0.5f}, Corner{33.0f, 47.0f, 0.75f, 0.5f}, Corner{25.0f, 51.0f, 0.25f, 0.75f}, Corner{33.0f, 51.0f, 0.75f, 0.75f}});
        ExpectOneDraw(*renderer, 2, 1);
    }

    TEST(RendererMinimumTest, ATurnedAndMirroredTextureArrivesWithItsCornersTurnedAndItsUvsSwapped) {
        auto renderer = MakeMinimal();
        const IntrusivePtr<ITexture> texture = MakeSquareTexture(*renderer);

        // A quarter turn about the center of the rect, mirrored left to right
        renderer->DrawTransformedTexture(*texture, nullptr, 10.0f, 20.0f, 4.0f, 2.0f, kColor, DrawTransform{90.0f, 12.0f, 21.0f, true, false});

        ASSERT_EQ(renderer->batches.size(), 1u);
        ExpectQuad(At(renderer->batches, 0), {Corner{31.0f, 45.0f, 1.0f, 0.0f}, Corner{31.0f, 53.0f, 0.0f, 0.0f}, Corner{27.0f, 45.0f, 1.0f, 1.0f}, Corner{27.0f, 53.0f, 0.0f, 1.0f}});
        ExpectOneDraw(*renderer, 2, 1);
    }

    TEST(RendererMinimumTest, ATurnedRectArrivesUntextured) {
        auto renderer = MakeMinimal();

        renderer->DrawTransformedRect(10.0f, 20.0f, 4.0f, 2.0f, kColor, DrawTransform{90.0f, 12.0f, 21.0f});

        ASSERT_EQ(renderer->batches.size(), 1u);
        EXPECT_EQ(At(renderer->batches, 0).texture, nullptr);
        ExpectQuad(At(renderer->batches, 0), {Corner{31.0f, 45.0f, 0.0f, 0.0f}, Corner{31.0f, 53.0f, 1.0f, 0.0f}, Corner{27.0f, 45.0f, 0.0f, 1.0f}, Corner{27.0f, 53.0f, 1.0f, 1.0f}});
        ExpectOneDraw(*renderer, 2, 0);
    }

    TEST(RendererMinimumTest, GeometryArrivesMovedMappedAndFadedWithItsWholeTrianglesOnly) {
        auto renderer = MakeMinimal();
        const GeometryVertex triangle[3] = {{0.0f, 0.0f, kColor, 0.0f, 0.0f}, {4.0f, 0.0f, kColor, 1.0f, 0.0f}, {0.0f, 2.0f, kColor, 0.0f, 1.0f}};
        const int indices[5] = {2, 0, 1, 0, 1};

        renderer->DrawGeometry(nullptr, triangle, indices, 10.0f, 20.0f);

        ASSERT_EQ(renderer->batches.size(), 1u);
        const Submitted& batch = At(renderer->batches, 0);
        EXPECT_EQ(batch.indices, (Vector<int>{2, 0, 1}));
        ASSERT_EQ(batch.vertices.size(), 3u);
        EXPECT_FLOAT_EQ(batch.vertices[0].x, 25.0f);
        EXPECT_FLOAT_EQ(batch.vertices[0].y, 47.0f);
        EXPECT_FLOAT_EQ(batch.vertices[1].x, 33.0f);
        EXPECT_FLOAT_EQ(batch.vertices[2].y, 51.0f);
        EXPECT_FLOAT_EQ(batch.vertices[2].v, 1.0f);
        EXPECT_EQ(batch.vertices[2].color.a, kFadedAlpha);
        ExpectOneDraw(*renderer, 1, 0);
    }

    TEST(RendererMinimumTest, TheBatchIsSubmittedUnderTheClipOfTheDraw) {
        auto renderer = MakeMinimal();
        const Rect clip{1.0f, 2.0f, 30.0f, 40.0f};

        renderer->PushClipRect(clip);
        renderer->DrawFilledRect(10.0f, 20.0f, 4.0f, 2.0f, kColor);
        renderer->PopClipRect();

        ASSERT_EQ(renderer->batches.size(), 1u);
        const Rect seen = Require(At(renderer->batches, 0).clip);
        EXPECT_FLOAT_EQ(seen.x, clip.x);
        EXPECT_FLOAT_EQ(seen.w, clip.w);
        EXPECT_FLOAT_EQ(At(renderer->batches, 0).vertices[0].x, 25.0f) << "the clip cuts no vertex";
    }

    TEST(RendererMinimumTest, AnEmptyClipOrABadDrawSubmitsAndCountsNothing) {
        auto renderer = MakeMinimal();
        const IntrusivePtr<ITexture> texture = MakeSquareTexture(*renderer);
        const GeometryVertex triangle[3] = {};
        const int good[3] = {0, 1, 2};
        const int past[3] = {0, 1, 3};
        const int negative[3] = {0, -1, 2};
        renderer->TakeRenderCounters();

        renderer->PushClipRect(Rect{0.0f, 0.0f, 0.0f, 0.0f});
        renderer->DrawFilledRect(0.0f, 0.0f, 4.0f, 4.0f, kColor);
        renderer->DrawTexture(*texture, nullptr, 0.0f, 0.0f, 4.0f, 4.0f);
        renderer->DrawTransformedTexture(*texture, nullptr, 0.0f, 0.0f, 4.0f, 4.0f, kColor, DrawTransform{30.0f});
        renderer->DrawGeometry(nullptr, triangle, good, 0.0f, 0.0f);
        renderer->PopClipRect();
        renderer->DrawGeometry(nullptr, triangle, past, 0.0f, 0.0f);
        renderer->DrawGeometry(nullptr, triangle, negative, 0.0f, 0.0f);
        renderer->DrawGeometry(nullptr, triangle, Span<const int>(good, 2), 0.0f, 0.0f);

        EXPECT_TRUE(renderer->batches.empty());
        const RenderCounters counters = renderer->TakeRenderCounters();
        EXPECT_EQ(counters.primitives, 0u);
        EXPECT_EQ(counters.drawCalls, 0u);
    }

    TEST(RendererMinimumTest, ABackendWithOnlyTheMinimumMakesNoHalfFloatTexture) {
        const IntrusivePtr<MinimalRenderer> renderer = MakeMinimal();
        const Array<uint16_t, 4> texel{};
        EXPECT_FALSE(renderer->CreateHdrTexture({1, 1, 1, texel}));
        EXPECT_EQ(renderer->TakeRenderCounters().textureUploadBytes, 0u);
    }

}  // namespace BECore::Tests
