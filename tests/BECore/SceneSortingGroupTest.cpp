#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/UIInput.h>
#include <BECore/PointerTargetComponentTest.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Scene/Components/ClipRectComponent.h>
#include <BECore/Scene/Components/QuadRendererComponent.h>
#include <BECore/Scene/Components/SortingGroupComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/NodeBox.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/ScenePick.h>
#include <BECore/SceneEventsTest.h>
#include <BECore/UI/UICanvasComponent.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <CoreSDL/SDLEvents.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr size_t kSteadyNodes = 100;
        constexpr int kSteadyFrames = 10;
        constexpr float kClipSize = 10.0f;
        constexpr float kInside = 10.0f;

        /// A node with a unit quad at x = @p id of the scene under @p parent (the root when null): the x of a recorded rect tells which node it was
        IntrusivePtr<SceneNode> AddQuad(Scene& scene, SceneNode* parent, float id, int32_t layer = 0) {
            auto node = scene.CreateNode(PoolString::Intern(Format("{}", static_cast<int>(id)).c_str()), parent);
            node->SetLayer(layer);
            AddNodeBox(*node, {id - SceneXOf(parent), 0.0f, 1.0f, 1.0f});
            node->AddComponent(BECore::New<QuadRendererComponent>());
            return node;
        }

        IntrusivePtr<SceneNode> AddGroup(Scene& scene, SceneNode* parent, float id, int32_t layer = 0) {
            auto node = AddQuad(scene, parent, id, layer);
            node->AddComponent(BECore::New<SortingGroupComponent>());
            return node;
        }

        IntrusivePtr<SceneNode> AddKeyed(Scene& scene, SceneNode& parent, float id, int32_t key, int32_t layer = 0) {
            auto node = AddQuad(scene, &parent, id, layer);
            node->SetDrawKey(key);
            return node;
        }

        bool Press(float x, float y) {
            SDL_MouseButtonEvent event{};
            event.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
            event.button = SDL_BUTTON_LEFT;
            event.down = true;
            event.clicks = 1;
            event.x = x;
            event.y = y;
            const bool taken = CoreManager::GetUIInput().DispatchMouseButtonDown(event);
            event.type = SDL_EVENT_MOUSE_BUTTON_UP;
            event.down = false;
            CoreManager::GetUIInput().DispatchMouseButtonUp(event);
            return taken;
        }

    }  // namespace

    class SceneSortingGroupTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _renderer = BECore::New<RecordingRenderer>();
            CoreManager::GetRendererManager().SetRenderer(_renderer);
            _scene = BECore::New<Scene>();
            _scene->Initialize();
        }

        void TearDown() override {
            _scene.Reset();
            CoreManager::GetRendererManager().SetRenderer({});
        }

        /// Draws once and returns the ids of the quads in draw order
        Vector<float> Draw() {
            _renderer->calls.clear();
            _scene->Draw();
            Vector<float> ids;
            for (const DrawCall& call : _renderer->calls) {
                ids.push_back(call.rect.x);
            }
            return ids;
        }

        /// @p nodes are every node under the root in the order they are expected to be drawn
        void ExpectRanks(std::initializer_list<const SceneNode*> nodes) {
            int32_t rank = 1;  // the root is first
            for (const SceneNode* node : nodes) {
                EXPECT_EQ(_scene->GetDrawRank(*node), rank) << node->GetName().CStr();
                ++rank;
            }
        }

        IntrusivePtr<RecordingRenderer> _renderer;
        IntrusivePtr<Scene> _scene;
    };

    TEST_F(SceneSortingGroupTest, InABlockTheGroupComesFirstThenTheLayersTheKeysOfItsChildrenAndTheTreeOrder) {
        auto group = AddGroup(*_scene, nullptr, 10);
        auto a = AddKeyed(*_scene, *group, 11, 2);
        AddQuad(*_scene, a.Get(), 12, -1);
        auto b = AddKeyed(*_scene, *group, 13, 1);
        AddQuad(*_scene, b.Get(), 14, -1);
        // The key of a node that is no child of the group says nothing: its place goes by the key of the child above it
        AddQuad(*_scene, b.Get(), 15)->SetDrawKey(9);
        AddKeyed(*_scene, *group, 16, 1);
        AddKeyed(*_scene, *group, 17, 0, -1);

        EXPECT_EQ(Draw(), (Vector<float>{10, 17, 14, 12, 13, 15, 16, 11}));
    }

    TEST_F(SceneSortingGroupTest, NothingFromOutsideComesIntoABlockAndTheBlockStandsAtTheGroupsLayer) {
        AddQuad(*_scene, nullptr, 1);
        auto group = AddGroup(*_scene, nullptr, 10);
        AddQuad(*_scene, group.Get(), 11, -5);
        AddQuad(*_scene, group.Get(), 12, 5);
        AddQuad(*_scene, nullptr, 2);
        AddQuad(*_scene, nullptr, 3, -1);
        AddQuad(*_scene, nullptr, 4, 1);

        EXPECT_EQ(Draw(), (Vector<float>{3, 1, 10, 11, 12, 2, 4}));

        group->SetLayer(2);

        EXPECT_EQ(Draw(), (Vector<float>{3, 1, 2, 4, 10, 11, 12}));
    }

    TEST_F(SceneSortingGroupTest, AGroupInAGroupIsABlockInTheBlock) {
        auto outer = AddGroup(*_scene, nullptr, 10);
        AddQuad(*_scene, outer.Get(), 11, 1);
        auto inner = AddGroup(*_scene, outer.Get(), 20);
        auto high = AddQuad(*_scene, inner.Get(), 21, 3);
        AddQuad(*_scene, inner.Get(), 22, -3);
        AddQuad(*_scene, outer.Get(), 12, -1);
        AddKeyed(*_scene, *outer, 13, 1);
        AddQuad(*_scene, nullptr, 2);

        EXPECT_EQ(Draw(), (Vector<float>{10, 12, 20, 22, 21, 13, 11, 2}));

        // The key of the inner group places its whole block in the outer one; the keys of its children order only them
        inner->SetDrawKey(2);
        high->SetDrawKey(-1);
        high->SetLayer(-3);

        EXPECT_EQ(Draw(), (Vector<float>{10, 12, 13, 20, 21, 22, 11, 2}));
    }

    TEST_F(SceneSortingGroupTest, TheRanksAndTheInputOrderAreTheDrawOrderBeforeAPassAfterAChangeAndAfterAPass) {
        auto outside = AddQuad(*_scene, nullptr, 1, 1);
        auto group = AddGroup(*_scene, nullptr, 10);
        auto high = AddQuad(*_scene, group.Get(), 11, 5);
        auto low = AddQuad(*_scene, group.Get(), 12, -5);
        const auto expectOrder = [&] {
            ExpectRanks({group.Get(), low.Get(), high.Get(), outside.Get()});
            const IComponent& quad = Require(high->GetComponent<QuadRendererComponent>());
            const IComponent& transform = Require(high->GetComponent<TransformComponent>());
            EXPECT_EQ(_scene->GetInputOrder(transform) / Scene::kMaxComponentsPerNode, 3);
            EXPECT_GT(_scene->GetInputOrder(quad), _scene->GetInputOrder(transform));
        };

        expectOrder();
        Draw();
        expectOrder();

        auto added = AddQuad(*_scene, group.Get(), 13);
        ExpectRanks({group.Get(), low.Get(), added.Get(), high.Get(), outside.Get()});
        Draw();
        ExpectRanks({group.Get(), low.Get(), added.Get(), high.Get(), outside.Get()});
    }

    TEST_F(SceneSortingGroupTest, ADrawKeyOrALayerChangeReordersAGroupAndAKeyOutsideOneDoesNothing) {
        auto first = AddQuad(*_scene, nullptr, 1);
        AddQuad(*_scene, nullptr, 2);
        auto group = AddGroup(*_scene, nullptr, 10);
        auto a = AddQuad(*_scene, group.Get(), 11);
        auto b = AddQuad(*_scene, group.Get(), 12);
        first->SetDrawKey(7);
        EXPECT_EQ(Draw(), (Vector<float>{1, 2, 10, 11, 12}));
        const uint32_t builds = _scene->GetDrawListBuilds();

        a->SetDrawKey(1);
        EXPECT_GT(_scene->GetDrawRank(*a), _scene->GetDrawRank(*b));
        EXPECT_EQ(Draw(), (Vector<float>{1, 2, 10, 12, 11}));
        a->SetDrawKey(1);
        Draw();
        EXPECT_EQ(_scene->GetDrawListBuilds(), builds + 1);

        a->SetLayer(-1);
        EXPECT_EQ(Draw(), (Vector<float>{1, 2, 10, 11, 12}));
    }

    TEST_F(SceneSortingGroupTest, AGroupComponentAddedOrRemovedAtRunTimeReordersTheRanksAtOnce) {
        auto parent = AddQuad(*_scene, nullptr, 1);
        auto child = AddQuad(*_scene, parent.Get(), 2, 5);
        auto sibling = AddQuad(*_scene, nullptr, 3);
        EXPECT_EQ(Draw(), (Vector<float>{1, 3, 2}));

        parent->AddComponent(BECore::New<SortingGroupComponent>());
        ExpectRanks({parent.Get(), child.Get(), sibling.Get()});
        EXPECT_EQ(Draw(), (Vector<float>{1, 2, 3}));

        parent->RemoveComponent("SortingGroupComponent"_intern);
        ExpectRanks({parent.Get(), sibling.Get(), child.Get()});
        EXPECT_EQ(Draw(), (Vector<float>{1, 3, 2}));
    }

    TEST_F(SceneSortingGroupTest, AClipInAGroupStaysWithItsSubtreeWhereverTheBlockOrdersIt) {
        auto group = AddGroup(*_scene, nullptr, 0);
        SetNodeSize(*group, {kClipSize, kClipSize});
        group->AddComponent(BECore::New<ClipRectComponent>());
        auto clip = AddKeyed(*_scene, *group, 1, 1);
        clip->AddComponent(BECore::New<ClipRectComponent>());
        AddQuad(*_scene, clip.Get(), 2, -1);
        AddQuad(*_scene, group.Get(), 3);
        AddQuad(*_scene, nullptr, 4);

        ASSERT_EQ(Draw(), (Vector<float>{0, 2, 3, 1, 4}));

        const Vector<DrawCall>& calls = _renderer->calls;
        ASSERT_TRUE(calls[1].clip.has_value() && calls[2].clip.has_value() && calls[3].clip.has_value());
        EXPECT_FLOAT_EQ(calls[1].clip->w, 1.0f);  // the clip of the node above it, one unit wide
        EXPECT_FLOAT_EQ(calls[2].clip->w, kClipSize);
        EXPECT_FLOAT_EQ(calls[3].clip->w, 1.0f);
        EXPECT_FALSE(calls[4].clip.has_value());
    }

    TEST_F(SceneSortingGroupTest, ASteadyPassOfAGroupedSceneRebuildsAndAllocatesNothing) {
        auto group = AddGroup(*_scene, nullptr, 0);
        for (size_t index = 0; index < kSteadyNodes; ++index) {
            AddKeyed(*_scene, *group, static_cast<float>(index), static_cast<int32_t>(index % 3), -static_cast<int32_t>(index % 2));
        }
        Draw();
        Draw();
        const uint32_t builds = _scene->GetDrawListBuilds();

        ExpectNoAllocations([&] {
            for (int frame = 0; frame < kSteadyFrames; ++frame) {
                _renderer->ClearCalls();
                _scene->Draw();
            }
        });

        EXPECT_EQ(_scene->GetDrawListBuilds(), builds);
    }

    TEST_F(SceneSortingGroupTest, ARankAskedAndARebuildOfAGroupedSceneAllocateNothingOnceWarm) {
        auto group = AddGroup(*_scene, nullptr, 0);
        for (size_t index = 0; index < kSteadyNodes; ++index) {
            AddQuad(*_scene, group.Get(), static_cast<float>(index));
        }
        auto moved = AddQuad(*_scene, group.Get(), 0);
        const auto change = [&](int32_t key) {
            moved->SetDrawKey(key);
            const int32_t rank = _scene->GetDrawRank(*moved);
            _renderer->ClearCalls();
            _scene->Draw();
            EXPECT_EQ(_scene->GetDrawRank(*moved), rank);
        };
        change(-1);
        change(1);
        change(-1);

        ExpectNoAllocations([&] {
            change(1);
            change(-1);
        });
    }

    /// Run-time visibility on a loaded, active scene: what takes input and what updates needs one
    class SceneSortingGroupVisibilityTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _renderer = BECore::New<RecordingRenderer>();
            CoreManager::GetRendererManager().SetRenderer(_renderer);

            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(R"(<SceneManager><scenes><scene type="Scene" name="S"><nodes>
  <node name="Under"><components>
    <component type="TransformComponent"/><component type="RectComponent" width="100" height="100"/>
    <component type="PointerTargetTestComponent"/></components></node>
  <node name="Panel"><components><component type="SortingGroupComponent"/></components><children>
    <node name="Over"><components>
      <component type="TransformComponent"/><component type="RectComponent" width="100" height="100"/>
      <component type="QuadRendererComponent"/><component type="PointerTargetTestComponent"/><component type="SceneEventCounter"/></components></node>
    <node name="Hud"><components><component type="UICanvasComponent"/></components></node>
  </children></node>
</nodes></scene></scenes></SceneManager>)"));
            _manager = BECore::New<SceneManager>();
            _manager->Deserialize(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
            Target("Under").script = &_under;
            Target("Over").script = &_over;
            Draw();
        }

        void TearDown() override {
            _manager.Reset();
            CoreManager::GetRendererManager().SetRenderer({});
        }

        void Draw() {
            _renderer->calls.clear();
            _manager->DrawAll();
        }

        Scene& GetScene() const {
            return Require(_manager->GetActiveScene());
        }

        SceneNode& Node(StringView name) const {
            return Require(FindNodeBelow(GetScene().GetRootNode(), name));
        }

        PointerTargetTestComponent& Target(StringView name) const {
            return Require(Node(name).GetComponent<PointerTargetTestComponent>());
        }

        IntrusivePtr<RecordingRenderer> _renderer;
        IntrusivePtr<SceneManager> _manager;
        TargetScript _under;
        TargetScript _over;
    };

    TEST_F(SceneSortingGroupVisibilityTest, AnInvisibleSubtreeIsNotDrawnTakesNoInputAndIsNotPicked) {
        const UICanvasComponent& canvas = Require(Node("Hud").GetComponent<UICanvasComponent>());
        ASSERT_EQ(_renderer->calls.size(), 1u);
        ASSERT_TRUE(canvas.TakesInput());
        ASSERT_EQ(ScenePick::PickAt(GetScene(), kInside, kInside).node, &Node("Over"));
        const int32_t rank = GetScene().GetDrawRank(Node("Over"));

        Node("Panel").SetVisible(false);
        EXPECT_FALSE(canvas.TakesInput());
        EXPECT_EQ(ScenePick::PickAt(GetScene(), kInside, kInside).node, &Node("Under"));
        Draw();

        EXPECT_TRUE(_renderer->calls.empty());
        EXPECT_EQ(GetScene().GetDrawRank(Node("Over")), rank);
        EXPECT_TRUE(Press(kInside, kInside));
        EXPECT_EQ(_over.Count(TargetCall::Press), 0u);
        EXPECT_EQ(_under.Count(TargetCall::Press), 1u);

        // The editor's flag is another switch: clearing it shows nothing that SetVisible() hid
        Node("Panel").SetEditorFlags(EditorFlags::Hidden);
        Node("Panel").SetEditorFlags(EditorFlags::None);
        Draw();
        EXPECT_TRUE(_renderer->calls.empty());

        Node("Panel").SetVisible(true);
        Draw();
        EXPECT_EQ(_renderer->calls.size(), 1u);
        EXPECT_TRUE(canvas.TakesInput());
        EXPECT_TRUE(Press(kInside, kInside));
        EXPECT_EQ(_over.Count(TargetCall::Press), 1u);
    }

    TEST_F(SceneSortingGroupVisibilityTest, AnInvisibleNodeStillUpdates) {
        SceneEventCounter& counter = Require(Node("Over").GetComponent<SceneEventCounter>());
        Node("Over").SetVisible(false);
        const int updates = counter.updateCount;

        _manager->UpdateAll();

        EXPECT_EQ(counter.updateCount, updates + 1);
    }

}  // namespace BECore::Tests
