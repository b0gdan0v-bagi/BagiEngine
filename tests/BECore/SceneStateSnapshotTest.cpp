// Every loaded scene taken as data and put back after changes of any kind (Edit/SceneStateSnapshot).

#include <BECore/Config/XmlDocument.h>
#include <BECore/Edit/PlayEvents.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Edit/SceneStateSnapshot.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneCatalog.h>
#include <BECore/Scene/SceneConfigWriter.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/SceneGeneratedNodesTypes.h>
#include <BECore/SceneStateSnapshotTest.h>
#include <BECore/UI/UICanvasComponent.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/ScopedContentMount.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/SceneEvents.h>
#include <Generated/SceneStateSnapshotTest.gen.hpp>
#include <gtest/gtest.h>

namespace BECore::Tests {

    void PlainListenerComponent::OnAttached() {
        Subscribe<SceneEvents::SceneUpdateEvent, &PlainListenerComponent::OnUpdate>(this);
    }

    void FrontNodeTestComponent::OnAttached() {
        Scene& scene = GetScene();
        scene.MoveNode(*scene.CreateNode("Front"_intern), nullptr, 0);
    }

    namespace {

        constexpr float kOutputWidth = 800.0f;
        constexpr float kOutputHeight = 600.0f;
        constexpr float kChangedX = 77.0f;

        constexpr const char* kHudFile = R"(<node name="Hud" layer="4"><components>
  <component type="UICanvasComponent"><elements><element type="UIElement" name="Score" x="10" y="20" width="100" height="30"/></elements></component>
</components></node>)";

        constexpr const char* kScreenFile = R"(<ui><elements><element type="UIElement" name="Title" x="5" y="6" width="50" height="20"/></elements></ui>)";

        constexpr const char* kScenes = R"(<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="A"><components>
      <component type="TransformComponent" x="1" y="2"/>
      <component type="RectComponent" width="3" height="4"/>
      <component type="PlainListenerComponent"/>
    </components></node>
    <node name="B" layer="3"><components><component type="GeneratingTestComponent" count="2"/></components><children>
      <node name="B1"><components><component type="PlainListenerComponent" enabled="false"/></components></node>
      <node name="B2"/>
    </children></node>
    <node ref="nodes/Hud"><components>
      <component type="UICanvasComponent"><elements><element type="UIElement" name="Score" x="40" y="20" width="100" height="30"/></elements></component>
    </components></node>
    <node name="Screen"><components><component type="UICanvasComponent" source="{}">
      <variants><variant when="orientation:landscape"><overrides><set element="Title" x="64" width="200"/></overrides></variant></variants>
    </component></components></node>
    <node name="C"/>
  </nodes></scene>
  <scene type="Scene" name="Other"><nodes>
    <node name="Foreign"><components><component type="TransformComponent" x="9"/><component type="PlainListenerComponent"/></components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        /// How many PlainListenerComponent objects kScenes makes
        constexpr int32_t kListeners = 3;

        void ExpectRect(const Rect& actual, const Rect& expected) {
            EXPECT_FLOAT_EQ(actual.x, expected.x);
            EXPECT_FLOAT_EQ(actual.y, expected.y);
            EXPECT_FLOAT_EQ(actual.w, expected.w);
            EXPECT_FLOAT_EQ(actual.h, expected.h);
        }

    }  // namespace

    class SceneStateSnapshotTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            PlainListenerComponent::alive = 0;
            _mount.emplace(_temp.Root());
            const Path content(_temp.PathOf("content"));
            WriteFile(content / "nodes" / "Hud.xml", kHudFile);
            _loader = MakeDirectoryNodeLoader(content);
            _config = Format(kScenes, _temp.Write("screen.ui.xml", kScreenFile));
            _manager = Load(_config);
        }

        void TearDown() override {
            _manager.Reset();
            CoreManager::GetResourceManager().ClearCache();
            _mount.reset();
        }

        IntrusivePtr<SceneManager> Load(const String& config) {
            XmlDocument document;
            EXPECT_TRUE(document.LoadFromString(config));
            IntrusivePtr<SceneManager> manager = LoadSceneManager(document.GetRoot(), _loader);
            manager->Initialize();
            return manager;
        }

        Scene& SceneNamed(PoolString name) {
            return Require(_manager->GetSceneByName(name));
        }

        Scene& Main() {
            return SceneNamed("Main"_intern);
        }

        SceneNode& Node(const char* name, PoolString scene = "Main"_intern) {
            SceneNode* node = FindNodeBelow(SceneNamed(scene).GetRootNode(), name);
            EXPECT_NE(node, nullptr) << name;
            return Require(node);
        }

        UICanvasComponent& Canvas(const char* name) {
            return Require(Node(name).GetComponent<UICanvasComponent>());
        }

        /// The first element of the canvas on @p node, as the next draw would lay it out
        UIElement& LaidOutElement(const char* node) {
            Canvas(node).UpdateLayout(kOutputWidth, kOutputHeight);
            return Require(At(Canvas(node).GetRoot().children, 0));
        }

        /// What a save of every scene writes over the loaded file
        String Saved() {
            XmlDocument document;
            EXPECT_TRUE(document.LoadFromString(_config));
            for (const IntrusivePtr<Scene>& scene : _manager->GetScenes()) {
                EXPECT_TRUE(WriteSceneToConfig(document.GetRoot().GetPugiNode(), *scene, &_loader));
            }
            return XmlTextIndented(document.GetRoot().GetPugiNode());
        }

        /// Every authored node with all its fields, the unsaved ones too, then "name:id:flags:sourceRef" of each, in tree order
        String Authored() {
            String out;
            const auto identify = [&out](const auto& self, const SceneNode& node) -> void {
                for (const auto& child : node.GetChildren()) {
                    if (!child->IsGenerated()) {
                        out += "{}:{}:{}:{} "_format(child->GetName().CStr(), child->GetRuntimeId(), static_cast<int32_t>(child->GetEditorFlags()), child->GetSourceRef().CStr());
                        self(self, *child);
                    }
                }
            };
            for (const IntrusivePtr<Scene>& scene : _manager->GetScenes()) {
                out += AuthoredNodesText(scene->GetRootNode());
                identify(identify, scene->GetRootNode());
            }
            return out;
        }

        void Remove(SceneNode& node) {
            Require(node.GetParent()).RemoveChild(&node);
        }

        /// Changes of every kind a running game or an editor makes
        void ChangeEverything() {
            MoveToX(Require(Node("A").GetComponent<TransformComponent>()), kChangedX);
            Node("A").SetEditorFlags(EditorFlags::Hidden);
            Node("C").SetName("Renamed"_intern);
            Node("B").SetLayer(-5);
            Remove(Node("B2"));
            Main().CreateNode("Added"_intern, &Node("A"))->SetGenerated(false);
            Main().CreateNode("Spawned"_intern);
            ASSERT_TRUE(Main().MoveNode(Node("B"), nullptr, 0));
            ASSERT_TRUE(Main().MoveNode(Node("A"), &Node("B")));
            LaidOutElement("Hud").style.rect.x = UILength::Px(kChangedX);
            Canvas("Hud").Invalidate();
            MoveToX(Require(Node("Foreign", "Other"_intern).GetComponent<TransformComponent>()), kChangedX);
            _manager->SetActiveScene("Other"_intern);
        }

        TestTempFolder _temp{"scene_state_snapshot"};
        Optional<ScopedContentMount> _mount;
        NodeFileLoader _loader;
        String _config;
        IntrusivePtr<SceneManager> _manager;
    };

    TEST_F(SceneStateSnapshotTest, ARestoreBringsEverySceneBackToWhatWasCaptured) {
        Node("B1").SetEditorFlags(EditorFlags::Locked);
        const String saved = Saved();
        const String authored = Authored();
        const SceneStateSnapshot snapshot = SceneStateSnapshot::Capture(*_manager);
        ASSERT_NO_FATAL_FAILURE(ChangeEverything());
        ASSERT_NE(Saved(), saved);

        ASSERT_TRUE(snapshot.Restore(*_manager));

        EXPECT_EQ(Saved(), saved);
        EXPECT_EQ(Authored(), authored);
        EXPECT_EQ(_manager->GetActiveScene(), &Main());
        EXPECT_TRUE(Main().IsActive());
        EXPECT_FALSE(SceneNamed("Other"_intern).IsActive());
    }

    TEST_F(SceneStateSnapshotTest, TheOldComponentsDieAndOnlyTheNewOnesListen) {
        const SceneStateSnapshot snapshot = SceneStateSnapshot::Capture(*_manager);
        Main().CreateNode("Spawned"_intern)->AddComponent(New<PlainListenerComponent>());
        ASSERT_EQ(PlainListenerComponent::alive, kListeners + 1);

        ASSERT_TRUE(snapshot.Restore(*_manager));

        EXPECT_EQ(PlainListenerComponent::alive, kListeners);
        PlainListenerComponent::heard = 0;
        SceneEvents::SceneUpdateEvent::Emit(0.0f);
        EXPECT_EQ(PlainListenerComponent::heard, kListeners);
    }

    TEST_F(SceneStateSnapshotTest, WhatAComponentMakesIsThereOnceAndWhatCodeSpawnedIsGone) {
        const String tree = TreeOf(Main().GetRootNode());
        const SceneStateSnapshot snapshot = SceneStateSnapshot::Capture(*_manager);
        Main().CreateNode("Spawned"_intern, &Node("C"));
        Remove(Node("Part0"));

        ASSERT_TRUE(snapshot.Restore(*_manager));
        ASSERT_TRUE(snapshot.Restore(*_manager));  // the snapshot is not used up

        EXPECT_EQ(TreeOf(Main().GetRootNode()), tree);
        EXPECT_TRUE(Node("Part0").IsGenerated());
    }

    TEST_F(SceneStateSnapshotTest, TheAuthoredOrderHoldsWhenAComponentPutsItsNodeAheadOfThem) {
        _config = R"(<SceneManager><scenes><scene type="Scene" name="Main"><nodes>
  <node name="First"/>
  <node name="Second"><components><component type="FrontNodeTestComponent"/></components></node>
  <node name="Third"/>
</nodes></scene></scenes></SceneManager>)";
        _manager = Load(_config);
        // Without the node of the component every authored one stands one place earlier than the restore finds it
        Remove(Node("Front"));
        const String saved = Saved();
        const SceneStateSnapshot snapshot = SceneStateSnapshot::Capture(*_manager);

        ASSERT_TRUE(snapshot.Restore(*_manager));

        EXPECT_EQ(Saved(), saved);
        EXPECT_EQ(TreeOf(Main().GetRootNode()), "Front First Second Third");
    }

    TEST_F(SceneStateSnapshotTest, ACanvasComesBackWithItsElementsAndAnElementOfItsSourceFileAsTheFileHasIt) {
        const Rect score = LaidOutElement("Hud").rect;
        const Rect title = LaidOutElement("Screen").rect;
        const SceneStateSnapshot snapshot = SceneStateSnapshot::Capture(*_manager);
        LaidOutElement("Hud").style.rect.x = UILength::Px(kChangedX);
        Canvas("Hud").GetRoot().AddChild("MadeByCode"_intern);
        Canvas("Hud").Invalidate();
        // A change of an element of the file itself, which no save of the scene holds either
        LaidOutElement("Screen").style.rect.y = UILength::Px(kChangedX);
        Canvas("Screen").Invalidate();

        ASSERT_TRUE(snapshot.Restore(*_manager));

        EXPECT_EQ(Canvas("Hud").GetRoot().children.size(), 1u);
        ExpectRect(LaidOutElement("Hud").rect, score);
        ASSERT_EQ(Canvas("Screen").GetRoot().children.size(), 1u);
        ExpectRect(LaidOutElement("Screen").rect, title);
        EXPECT_EQ(Node("Hud").GetSourceRef(), "nodes/Hud"_intern);
    }

    TEST_F(SceneStateSnapshotTest, ASceneThatIsNotLoadedIsReportedAndNoNodeIsTouched) {
        const SceneStateSnapshot snapshot = SceneStateSnapshot::Capture(*_manager);
        // The same file loaded again: other scenes, whose roots the snapshot does not know
        _manager = Load(_config);
        ASSERT_NO_FATAL_FAILURE(ChangeEverything());
        const String authored = Authored();

        EXPECT_FALSE(snapshot.Restore(*_manager));

        EXPECT_EQ(Authored(), authored);
    }

    /// A scene of another manager (what the file says) put over the live one of the same name
    class SceneReloadTest : public SceneStateSnapshotTest {
    protected:
        /// What a holder of a pointer into a scene hears of a swap
        struct Order : SubscriptionHolder {
            explicit Order(Vector<String>& log) : _log(log) {
                Subscribe<ScenesWillRestoreEvent, &Order::OnWill>(this);
                Subscribe<ScenesRestoredEvent, &Order::OnRestored>(this);
            }

            void OnWill() {
                _log.push_back("will");
            }

            void OnRestored() {
                _log.push_back("restored");
            }

            Vector<String>& _log;
        };

        bool Reload(const SceneManager& file) {
            return ReplaceSceneNodes(*_manager, "Main"_intern, SceneStateSnapshot::CaptureScene(file, "Main"_intern));
        }
    };

    TEST_F(SceneReloadTest, EditedNodesComeBackAsTheFileHasThemAndTheOtherScenesStay) {
        const IntrusivePtr<SceneManager> file = Load(_config);
        MoveToX(Require(Node("Foreign", "Other"_intern).GetComponent<TransformComponent>()), kChangedX);
        _manager->SetActiveScene("Other"_intern);
        const String expected = Saved();  // Main as the file has it, Other edited
        ASSERT_NO_FATAL_FAILURE(ChangeEverything());
        ASSERT_NE(Saved(), expected);

        ASSERT_TRUE(Reload(*file));

        EXPECT_EQ(Saved(), expected);
        EXPECT_EQ(_manager->GetActiveScene(), &SceneNamed("Other"_intern));
        EXPECT_EQ(TreeOf(Main().GetRootNode()), TreeOf(Require(file->GetSceneByName("Main"_intern)).GetRootNode()));
    }

    TEST_F(SceneReloadTest, TheTwoEventsBracketTheSwapAndTheNodesAreMadeAnew) {
        Vector<String> log;
        const Order order(log);
        const IntrusivePtr<SceneManager> file = Load(_config);
        const IntrusivePtr<SceneNode> held(&Node("A"));

        ASSERT_TRUE(Reload(*file));

        ASSERT_EQ(log.size(), 2u);
        EXPECT_EQ(log[0], "will");
        EXPECT_EQ(log[1], "restored");
        EXPECT_NE(&Node("A"), held.Get());
    }

    TEST_F(SceneReloadTest, TheHistoryOfTheScenePutBackHoldsNoStepAndIsSaved) {
        const IntrusivePtr<SceneManager> file = Load(_config);
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        history.Clear();
        history.Bind(Main());
        history.MarkChangedOutside();
        ASSERT_TRUE(history.IsDirty());

        ASSERT_TRUE(Reload(*file));

        EXPECT_FALSE(history.IsDirty());
        EXPECT_EQ(history.GetSteps().GetStepCount(), 0u);
        history.Clear();
    }

    TEST_F(SceneReloadTest, ASceneTheLiveManagerLacksIsNotPutBack) {
        const IntrusivePtr<SceneManager> file = Load(_config);
        Vector<String> log;
        const Order order(log);

        EXPECT_FALSE(ReplaceSceneNodes(*_manager, "Nowhere"_intern, SceneStateSnapshot::CaptureScene(*file, "Main"_intern)));

        EXPECT_TRUE(log.empty());
    }

}  // namespace BECore::Tests
