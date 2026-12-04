#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Scene/Components/ClipRectComponent.h>
#include <BECore/Scene/Components/QuadRendererComponent.h>
#include <BECore/Scene/Components/SpriteRendererComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/NodeBox.h>
#include <BECore/Scene/Scene.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kTextureSize = 4;
        constexpr size_t kBytesPerPixel = 4;
        constexpr float kOutputWidth = 800.0f;
        constexpr float kOutputHeight = 600.0f;
        constexpr float kTolerance = 1e-3f;
        constexpr float kEighthTurn = 45.0f;
        constexpr float kQuarterTurn = 90.0f;
        constexpr float kHalfDiagonal = 7.0710678f;  // of a square of 10
        constexpr int kWarmFrames = 3;
        const Rect kSource{1.0f, 1.0f, 2.0f, 2.0f};  // the middle of the texture: UVs 0.25 to 0.75

        void ExpectRect(const Rect& rect, const Rect& wanted) {
            EXPECT_NEAR(rect.x, wanted.x, kTolerance);
            EXPECT_NEAR(rect.y, wanted.y, kTolerance);
            EXPECT_NEAR(rect.w, wanted.w, kTolerance);
            EXPECT_NEAR(rect.h, wanted.h, kTolerance);
        }

        /// The corners of a draw of geometry, in the order top left, top right, bottom left, bottom right of the box
        void ExpectCorners(const DrawCall& call, const Array<Vec2, 4>& wanted) {
            EXPECT_EQ(call.kind, DrawKind::Geometry);
            ASSERT_EQ(call.vertices.size(), wanted.size());
            for (size_t index = 0; index < wanted.size(); ++index) {
                EXPECT_NEAR(call.vertices[index].x, wanted[index].x, kTolerance) << index;
                EXPECT_NEAR(call.vertices[index].y, wanted[index].y, kTolerance) << index;
            }
        }

        void ExpectUvs(const DrawCall& call, const Array<Vec2, 4>& wanted) {
            ASSERT_EQ(call.vertices.size(), wanted.size());
            for (size_t index = 0; index < wanted.size(); ++index) {
                EXPECT_NEAR(call.vertices[index].u, wanted[index].x, kTolerance) << index;
                EXPECT_NEAR(call.vertices[index].v, wanted[index].y, kTolerance) << index;
            }
        }

    }  // namespace

    class SceneDrawScaleTest : public ::testing::Test {
    protected:
        void SetUp() override {
            EngineEnvironment::EnsureCoreServices();
            _renderer = New<RecordingRenderer>();
            _renderer->width = kOutputWidth;
            _renderer->height = kOutputHeight;
            CoreManager::GetRendererManager().SetRenderer(_renderer);
            _scene = New<Scene>();
            _scene->Initialize();
        }

        void TearDown() override {
            _scene.Reset();
            CoreManager::GetRendererManager().SetRenderer({});
        }

        IntrusivePtr<SceneNode> AddBox(const Rect& rect, SceneNode* parent = nullptr) {
            auto node = _scene->CreateNode("Box"_intern, parent);
            AddNodeBox(*node, rect);
            return node;
        }

        IntrusivePtr<SceneNode> AddQuad(const Rect& rect, SceneNode* parent = nullptr) {
            auto node = AddBox(rect, parent);
            node->AddComponent(New<QuadRendererComponent>());
            return node;
        }

        /// A box with a sprite of a white square texture
        IntrusivePtr<SpriteRendererComponent> AddSprite(const Rect& rect, SceneNode* parent = nullptr) {
            const Vector<uint8_t> pixels(static_cast<size_t>(kTextureSize) * kTextureSize * kBytesPerPixel, 255);
            auto sprite = New<SpriteRendererComponent>();
            sprite->SetTexture(_renderer->CreateTexture(pixels.data(), kTextureSize, kTextureSize));
            AddBox(rect, parent)->AddComponent(sprite);
            return sprite;
        }

        /// A node of no size at (@p x, 100) that stretches what is below it to @p scaleX times the width
        IntrusivePtr<SceneNode> AddStretcher(float scaleX = 2.0f, float x = 100.0f) {
            auto node = AddBox({x, 100.0f, 0.0f, 0.0f});
            Require(node->FindTransform()).SetScale2D({scaleX, 1.0f});
            return node;
        }

        static TransformComponent& TransformOf(const IComponent& component) {
            return Require(component.GetNode().FindTransform());
        }

        void Draw() {
            _renderer->ClearCalls();
            _scene->Draw();
        }

        const DrawCall& OnlyCall() {
            Draw();
            EXPECT_EQ(_renderer->calls.size(), 1u);
            return At(_renderer->calls, 0);
        }

        IntrusivePtr<RecordingRenderer> _renderer;
        IntrusivePtr<Scene> _scene;
    };

    TEST_F(SceneDrawScaleTest, AScaledQuadIsAPlainRectAboutThePivot) {
        const auto node = AddQuad({10.0f, 20.0f, 100.0f, 50.0f});
        Require(node->FindTransform()).SetScale2D({2.0f, 3.0f});

        const DrawCall& call = OnlyCall();

        EXPECT_EQ(call.kind, DrawKind::Rect);
        ExpectRect(call.rect, {-40.0f, -30.0f, 200.0f, 150.0f});
    }

    TEST_F(SceneDrawScaleTest, ATurnedAndScaledQuadTurnsItsScaledRectAboutThePivot) {
        const auto node = AddQuad({100.0f, 100.0f, 100.0f, 50.0f});
        Require(node->FindTransform()).SetScale2D({2.0f, 2.0f});
        Require(node->FindTransform()).SetRotationDegrees(kQuarterTurn);

        ExpectCorners(OnlyCall(), {Vec2{200.0f, 25.0f}, Vec2{200.0f, 225.0f}, Vec2{100.0f, 25.0f}, Vec2{100.0f, 225.0f}});
    }

    TEST_F(SceneDrawScaleTest, AMirroredQuadIsAPlainRect) {
        const auto node = AddQuad({10.0f, 20.0f, 100.0f, 50.0f});
        Require(node->FindTransform()).SetScale2D({-1.0f, -1.0f});

        const DrawCall& call = OnlyCall();

        EXPECT_EQ(call.kind, DrawKind::Rect);
        ExpectRect(call.rect, {10.0f, 20.0f, 100.0f, 50.0f});
    }

    TEST_F(SceneDrawScaleTest, AMirrorOfTheNodeSwapsTheSourceOfASpriteAndUndoesTheSpritesOwn) {
        const auto sprite = AddSprite({0.0f, 0.0f, 100.0f, 50.0f});
        sprite->_srcRect = kSource;

        TransformOf(*sprite).SetScale2D({-1.0f, 1.0f});
        const DrawCall& mirrored = OnlyCall();
        ExpectCorners(mirrored, {Vec2{0.0f, 0.0f}, Vec2{100.0f, 0.0f}, Vec2{0.0f, 50.0f}, Vec2{100.0f, 50.0f}});
        ExpectUvs(mirrored, {Vec2{0.75f, 0.25f}, Vec2{0.25f, 0.25f}, Vec2{0.75f, 0.75f}, Vec2{0.25f, 0.75f}});

        TransformOf(*sprite).SetScale2D({1.0f, -1.0f});
        ExpectUvs(OnlyCall(), {Vec2{0.25f, 0.75f}, Vec2{0.75f, 0.75f}, Vec2{0.25f, 0.25f}, Vec2{0.75f, 0.25f}});

        sprite->_flipY = true;
        const DrawCall& plain = OnlyCall();
        EXPECT_EQ(plain.kind, DrawKind::Texture);
        ExpectRect(plain.rect, {0.0f, 0.0f, 100.0f, 50.0f});
    }

    TEST_F(SceneDrawScaleTest, AContainSpriteIsFittedInTheUnscaledBoxAndStretchedWithIt) {
        const auto sprite = AddSprite({0.0f, 0.0f, 100.0f, 50.0f});
        sprite->_fit = SpriteFit::Contain;

        TransformOf(*sprite).SetScale2D({2.0f, 1.0f});

        // The square of 50 in the middle of the box, twice as wide
        const DrawCall& call = OnlyCall();
        EXPECT_EQ(call.kind, DrawKind::Texture);
        ExpectRect(call.rect, {0.0f, 0.0f, 100.0f, 50.0f});
    }

    TEST_F(SceneDrawScaleTest, AShearedQuadIsTheGeometryOfItsCorners) {
        const auto stretcher = AddStretcher();
        const auto node = AddQuad({0.0f, 0.0f, 10.0f, 10.0f}, stretcher.Get());
        Require(node->FindTransform()).SetRotationDegrees(kEighthTurn);
        Require(node->GetComponent<QuadRendererComponent>())._color = Color{9, 8, 7, 255};

        const DrawCall& call = OnlyCall();

        // A diamond about (110, 105), twice as wide as high
        ExpectCorners(call, {Vec2{110.0f, 105.0f - kHalfDiagonal}, Vec2{110.0f + 2.0f * kHalfDiagonal, 105.0f}, Vec2{110.0f - 2.0f * kHalfDiagonal, 105.0f}, Vec2{110.0f, 105.0f + kHalfDiagonal}});
        EXPECT_EQ(call.texture, nullptr);
        EXPECT_EQ(call.color.r, 9);
        EXPECT_EQ(call.indices, (Vector<int>{0, 1, 2, 2, 1, 3}));
    }

    TEST_F(SceneDrawScaleTest, AShearedSpriteTakesItsSourceFlipsAndBlend) {
        const auto stretcher = AddStretcher();
        const auto sprite = AddSprite({0.0f, 0.0f, 10.0f, 10.0f}, stretcher.Get());
        TransformOf(*sprite).SetRotationDegrees(kEighthTurn);
        sprite->_srcRect = kSource;
        sprite->_flipX = true;
        sprite->_blend = BlendMode::Add;

        const DrawCall& call = OnlyCall();

        EXPECT_NE(call.texture, nullptr);
        EXPECT_EQ(call.blend, BlendMode::Add);
        ExpectUvs(call, {Vec2{0.75f, 0.25f}, Vec2{0.25f, 0.25f}, Vec2{0.75f, 0.75f}, Vec2{0.25f, 0.75f}});
        EXPECT_EQ(_renderer->GetBlendMode(), BlendMode::Alpha);
    }

    TEST_F(SceneDrawScaleTest, TheCornersOfAShearedBoxHoldAMirrorAboveIt) {
        const auto stretcher = AddStretcher(-2.0f);
        const auto sprite = AddSprite({0.0f, 0.0f, 10.0f, 10.0f}, stretcher.Get());
        TransformOf(*sprite).SetRotationDegrees(kEighthTurn);

        const DrawCall& call = OnlyCall();

        ExpectCorners(call, {Vec2{90.0f, 105.0f - kHalfDiagonal}, Vec2{90.0f - 2.0f * kHalfDiagonal, 105.0f}, Vec2{90.0f + 2.0f * kHalfDiagonal, 105.0f}, Vec2{90.0f, 105.0f + kHalfDiagonal}});
        ExpectUvs(call, {Vec2{0.0f, 0.0f}, Vec2{1.0f, 0.0f}, Vec2{0.0f, 1.0f}, Vec2{1.0f, 1.0f}});
    }

    TEST_F(SceneDrawScaleTest, AShearedContainSpriteIsFittedInTheUnscaledBox) {
        const auto stretcher = AddStretcher();
        const auto sprite = AddSprite({0.0f, 0.0f, 20.0f, 10.0f}, stretcher.Get());
        TransformOf(*sprite).SetRotationDegrees(kEighthTurn);
        sprite->_fit = SpriteFit::Contain;

        // The square of 10 in the middle of the box, about (120, 105)
        ExpectCorners(OnlyCall(),
                      {Vec2{120.0f, 105.0f - kHalfDiagonal}, Vec2{120.0f + 2.0f * kHalfDiagonal, 105.0f}, Vec2{120.0f - 2.0f * kHalfDiagonal, 105.0f}, Vec2{120.0f, 105.0f + kHalfDiagonal}});
    }

    TEST_F(SceneDrawScaleTest, AShearedBoxIsCulledByItsCorners) {
        // Ten times as wide, the diamond reaches 70.7 to the left of its centre, 50 right of the stretcher: far past the upright rect
        const auto stretcher = AddStretcher(10.0f, kOutputWidth + 10.0f);
        const auto node = AddQuad({0.0f, 0.0f, 10.0f, 10.0f}, stretcher.Get());
        Require(node->FindTransform()).SetRotationDegrees(kEighthTurn);
        Draw();
        EXPECT_EQ(_renderer->calls.size(), 1u);

        Require(stretcher->FindTransform()).SetPosition2D({kOutputWidth + 25.0f, 100.0f});
        Draw();

        EXPECT_TRUE(_renderer->calls.empty());
    }

    TEST_F(SceneDrawScaleTest, ABoxIsCulledWhereTheScaleAboveItPutsIt) {
        const auto parent = AddBox({0.0f, 0.0f, 0.0f, 0.0f});
        AddQuad({5000.0f, 0.0f, 100.0f, 100.0f}, parent.Get());
        Draw();
        EXPECT_TRUE(_renderer->calls.empty());

        Require(parent->FindTransform()).SetScale2D({0.1f, 0.1f});

        ExpectRect(OnlyCall().rect, {500.0f, 0.0f, 10.0f, 10.0f});
    }

    TEST_F(SceneDrawScaleTest, AScaledNodeClipsItsSubtreeToItsScaledRect) {
        const auto parent = AddBox({100.0f, 100.0f, 50.0f, 50.0f});
        parent->AddComponent(New<ClipRectComponent>());
        Require(parent->FindTransform()).SetScale2D({2.0f, 2.0f});
        AddQuad({0.0f, 0.0f, 10.0f, 10.0f}, parent.Get());

        const DrawCall& call = OnlyCall();

        ExpectRect(call.rect, {75.0f, 75.0f, 20.0f, 20.0f});
        ExpectRect(Require(call.clip), {75.0f, 75.0f, 100.0f, 100.0f});
    }

    TEST_F(SceneDrawScaleTest, ABoxScaledToNothingDrawsNothing) {
        const auto quad = AddQuad({10.0f, 10.0f, 100.0f, 50.0f});
        const auto sprite = AddSprite({10.0f, 100.0f, 100.0f, 50.0f});
        Require(quad->FindTransform()).SetScale2D({0.0f, 1.0f});
        TransformOf(*sprite).SetScale2D({1.0f, 0.0f});

        Draw();

        EXPECT_TRUE(_renderer->calls.empty());
    }

    TEST_F(SceneDrawScaleTest, ASteadyPassOverShearedNodesAllocatesNothing) {
        const auto stretcher = AddStretcher();
        const auto node = AddQuad({0.0f, 0.0f, 10.0f, 10.0f}, stretcher.Get());
        Require(node->FindTransform()).SetRotationDegrees(kEighthTurn);
        const auto sprite = AddSprite({20.0f, 0.0f, 10.0f, 10.0f}, stretcher.Get());
        TransformOf(*sprite).SetRotationDegrees(kEighthTurn);
        for (int i = 0; i < kWarmFrames; ++i) {
            Draw();
            _renderer->TakeRenderCounters();
        }

        ExpectNoAllocations([this] {
            Draw();
            _renderer->TakeRenderCounters();
        });

        EXPECT_EQ(_renderer->calls.size(), 2u);
    }

}  // namespace BECore::Tests
