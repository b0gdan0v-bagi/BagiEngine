// The edits a scene history makes and records, taken back and made again, and what it knows about the saved scene (Edit/SceneEditHistory).

#include <BECore/Control/JsonDeserializer.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditEvents.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Edit/SceneStateSnapshot.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Components/QuadRendererComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneCatalog.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <BECore/SceneEditHistoryTest.h>
#include <BECore/SceneEventsTest.h>
#include <BECore/UI/UICanvasComponent.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Events/SceneEvents.h>
#include <Generated/SceneEditHistoryTest.gen.hpp>
#include <LuauHost/ScriptComponent.h>
#include <Widgets/EditorLayout/PageLeaveGuard.h>
#include <Widgets/SceneEditor/SceneEditorWidget.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kEditedScene = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="A"><components>
      <component type="TransformComponent" x="1" y="2"/>
      <component type="RectComponent" width="3" height="4"/>
      <component type="SceneEventCounter"/>
    </components></node>
    <node name="B" layer="2"><components><component type="TransformComponent" x="5"/></components><children>
      <node name="B1"><components><component type="QuadRendererComponent"/></components></node>
      <node name="B2"/>
    </children></node>
    <node name="C"/>
    <node name="Hud"><components><component type="UICanvasComponent"><elements><element type="UIElement" name="Panel"/></elements></component></components></node>
  </nodes></scene>
  <scene type="Scene" name="Other"><nodes><node name="Foreign"/></nodes></scene>
</scenes></SceneManager>)";

        constexpr float kMovedX = 40.0f;

        struct AppliedLog : SubscriptionHolder {
            AppliedLog() {
                Subscribe<SceneEditAppliedEvent, &AppliedLog::OnApplied>(this);
            }

            void OnApplied(const SceneEditAppliedEvent& event) {
                ++count;
                node = event.node;
                treeChanged = event.treeChanged;
            }

            int32_t count = 0;
            uint64_t node = 0;
            bool treeChanged = false;
        };

    }  // namespace

    class SceneEditHistoryTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(kEditedScene));
            _manager = LoadTestScenes(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
            _scene = _manager->GetSceneByName("Main"_intern);
            ASSERT_NE(_scene, nullptr);
            _history.Bind(*_scene);
        }

        void TearDown() override {
            CoreManager::GetPlaySession().Reset();
            // What a test of the widget or of the catalog leaves in the engine's own
            CoreManager::GetSceneEditHistory().Clear();
            EngineEnvironment::UseSceneManager({});
            _manager.Reset();
        }

        SceneNode& Node(const char* name) {
            SceneNode* node = FindNodeBelow(_scene->GetRootNode(), name);
            EXPECT_NE(node, nullptr) << name;
            return Require(node);
        }

        TransformComponent& Transform(const char* name) {
            return Require(Node(name).GetComponent<TransformComponent>());
        }

        String Written() const {
            return AuthoredNodesText(_scene->GetRootNode());
        }

        /// The change @p edit makes to @p component as one step
        template <typename TEdit>
        bool EditComponent(IComponent& component, TEdit&& edit, StringView mergeTarget = {}) {
            IComponent* const components[] = {&component};
            _history.BeginEdit(*_scene, _capture, components);
            edit();
            return _history.CommitEdit(*_scene, _capture, "Edit", mergeTarget);
        }

        /// A script of the file @p name with a stored value of its own, as a load makes one
        static IntrusivePtr<IComponent> MakeScript(const char* name) {
            pugi::xml_document document;
            const String text = Format(R"(<component type="ScriptComponent" script="assets/{0}.luau"><values><item name="tag" type="string" value="{0}"/></values></component>)", name);
            EXPECT_TRUE(document.load_string(text.c_str()));
            return DeserializeComponent(document.document_element(), "test");
        }

        /// The script at @p at among the components of the node, which after an undo is a new object
        ScriptComponent& Script(const char* node, size_t at) {
            return static_cast<ScriptComponent&>(Require(At(Node(node).GetComponents(), at)));
        }

        /// The files of the scripts of the node `C`, in order
        String ScriptsOfC() {
            String names;
            for (size_t i = 0; i < Node("C").GetComponents().size(); ++i) {
                names += Script("C", i)._script.substr(StringView("assets/").size(), 1);
            }
            return names;
        }

        UICanvasComponent& Canvas() {
            return Require(Node("Hud").GetComponent<UICanvasComponent>());
        }

        /// The element of the canvas, found again: a restored canvas holds new ones
        UIElement& Panel() {
            return Require(At(Canvas().GetRoot().children, 0));
        }

        void MovePanel(float x) {
            ASSERT_TRUE(EditComponent(Canvas(), [&] { Panel().style.rect.x = UILength::Px(x); }));
        }

        Vector<IntrusivePtr<UIElement>> UnsavedRects() {
            Vector<IntrusivePtr<UIElement>> rects;
            _history.CollectUnsavedRects(*_scene, rects);
            return rects;
        }

        IntrusivePtr<SceneManager> _manager;
        Scene* _scene = nullptr;
        SceneEditHistory _history;
        SceneEditCapture _capture;
    };

    TEST_F(SceneEditHistoryTest, EveryEditIsTakenBackAndMadeAgain) {
        const auto check = [this](const char* what, auto&& edit) {
            SCOPED_TRACE(what);
            const String before = Written();
            const size_t steps = _history.GetSteps().GetStepCount();
            edit();
            const String after = Written();
            ASSERT_NE(after, before);
            ASSERT_EQ(_history.GetSteps().GetStepCount(), steps + 1);
            // Twice: the second round runs on what the first one made anew
            for (int32_t round = 0; round < 2; ++round) {
                ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
                EXPECT_EQ(Written(), before);
                ASSERT_EQ(_history.Redo(*_scene), EditResult::Applied);
                EXPECT_EQ(Written(), after);
            }
        };
        const String start = Written();

        check("add node", [&] { ASSERT_TRUE(_history.AddNode(*_scene, "New"_intern, &Node("B"))); });
        check("add component", [&] { ASSERT_TRUE(_history.AddComponent(*_scene, Node("New"), New<TransformComponent>())); });
        check("edit component", [&] { ASSERT_TRUE(EditComponent(Transform("New"), [&] { MoveToX(Transform("New"), kMovedX); })); });
        check("replace component", [&] { ASSERT_TRUE(_history.AddComponent(*_scene, Node("A"), New<TransformComponent>())); });
        check("remove component", [&] { ASSERT_TRUE(_history.RemoveComponent(*_scene, Node("A"), "SceneEventCounter")); });
        check("rename", [&] { ASSERT_TRUE(_history.RenameNode(*_scene, Node("B1"), "Renamed"_intern)); });
        check("layer", [&] { ASSERT_TRUE(_history.SetNodeLayer(*_scene, Node("Renamed"), 7)); });
        check("move", [&] { ASSERT_TRUE(_history.MoveNode(*_scene, Node("A"), &Node("B"), 1)); });
        check("move within a parent", [&] { ASSERT_TRUE(_history.MoveNode(*_scene, Node("Renamed"), &Node("B"), Scene::kAppend)); });
        check("duplicate", [&] { ASSERT_TRUE(_history.DuplicateNode(*_scene, Node("B"))); });
        check("remove subtree", [&] { ASSERT_TRUE(_history.RemoveNode(*_scene, Node("B"))); });
        check("a node other code added", [&] {
            const IntrusivePtr<SceneNode> added = _scene->CreateNode("Dropped"_intern);
            added->SetGenerated(false);
            ASSERT_TRUE(_history.RecordAddedNode(*_scene, *added));
        });
        check("a node other code moved", [&] {
            const NodePlace place = PlaceOf(Node("C"));
            ASSERT_TRUE(_scene->MoveNode(Node("C"), nullptr, 0));
            ASSERT_TRUE(_history.RecordMovedNode(*_scene, Node("C"), place));
        });

        // All the way, so the older steps find the nodes and components that the undo of the younger ones made again
        const String end = Written();
        ASSERT_EQ(_history.JumpTo(*_scene, 0), EditResult::Applied);
        EXPECT_EQ(Written(), start);
        ASSERT_EQ(_history.JumpTo(*_scene, _history.GetSteps().GetStepCount()), EditResult::Applied);
        EXPECT_EQ(Written(), end);
    }

    TEST_F(SceneEditHistoryTest, AnEditOfSeveralComponentsIsOneStep) {
        const String before = Written();
        IComponent* const both[] = {&Transform("A"), &Transform("B")};
        _history.BeginEdit(*_scene, _capture, both);
        MoveToX(Transform("A"), kMovedX);
        MoveToX(Transform("B"), kMovedX);
        ASSERT_TRUE(_history.CommitEdit(*_scene, _capture, "Move two"));

        EXPECT_EQ(_history.GetSteps().GetStepCount(), 1u);
        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(Written(), before);
    }

    TEST_F(SceneEditHistoryTest, AnEditThatIsNotOpenOrChangedNothingRecordsNothing) {
        EXPECT_FALSE(EditComponent(Transform("A"), [] {}));
        MoveToX(Transform("A"), kMovedX);
        EXPECT_FALSE(_history.CommitEdit(*_scene, _capture, "Twice"));
        IComponent* const components[] = {&Transform("A")};
        _history.BeginEdit(*_scene, _capture, components);
        _capture.Release();
        MoveToX(Transform("A"), 0.0f);
        EXPECT_FALSE(_history.CommitEdit(*_scene, _capture, "Released"));

        EXPECT_FALSE(_history.RenameNode(*_scene, Node("A"), "A"_intern));
        EXPECT_FALSE(_history.SetNodeLayer(*_scene, Node("A"), 0));
        EXPECT_FALSE(_history.MoveNode(*_scene, Node("Hud"), nullptr, Scene::kAppend)) << "it is the last already";
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 0u);
        EXPECT_FALSE(_history.IsDirty());
    }

    TEST_F(SceneEditHistoryTest, WhatIsNotBelowTheRootOfTheSceneIsNotEdited) {
        Scene& other = Require(_manager->GetSceneByName("Other"_intern));
        SceneNode& foreign = Require(FindNodeBelow(other.GetRootNode(), "Foreign"));
        const IntrusivePtr<SceneNode> removed(&Node("C"));
        _scene->GetRootNode().RemoveChild(removed.Get());
        const String before = Written();

        EXPECT_FALSE(_history.RemoveNode(*_scene, _scene->GetRootNode()));
        EXPECT_FALSE(_history.RemoveNode(*_scene, foreign));
        EXPECT_FALSE(_history.RenameNode(*_scene, *removed, "Gone"_intern));
        EXPECT_FALSE(_history.AddNode(*_scene, "Under"_intern, removed.Get()));
        EXPECT_FALSE(_history.AddComponent(*_scene, foreign, New<TransformComponent>()));
        EXPECT_FALSE(_history.DuplicateNode(*_scene, foreign));
        EXPECT_FALSE(_history.RemoveComponent(*_scene, Node("A"), "QuadRendererComponent"));

        EXPECT_EQ(Written(), before);
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 0u);
    }

    TEST_F(SceneEditHistoryTest, TheSceneRootTakesNoComponentWhileTheScenesAreEdited) {
        CoreManager::GetPlaySession().BeginEditing();
        SceneNode& root = _scene->GetRootNode();

        EXPECT_FALSE(_history.AddComponent(*_scene, root, New<TransformComponent>()));
        EXPECT_FALSE(_history.InsertComponent(*_scene, root, New<QuadRendererComponent>(), 0));

        EXPECT_TRUE(root.GetComponents().empty());
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 0u);
        EXPECT_FALSE(_history.IsDirty());
    }

    TEST_F(SceneEditHistoryTest, InAPlayTheSceneRootTakesAComponent) {
        CoreManager::GetPlaySession().Reset();  // a session that plays
        SceneNode& root = _scene->GetRootNode();

        EXPECT_TRUE(_history.AddComponent(*_scene, root, New<TransformComponent>()));
        EXPECT_TRUE(_history.InsertComponent(*_scene, root, New<QuadRendererComponent>(), 0));

        EXPECT_EQ(root.GetComponents().size(), 2u);
    }

    TEST_F(SceneEditHistoryTest, TheRenamesAndLayersOfOneGestureMerge) {
        const uint64_t id = Node("A").GetRuntimeId();
        const auto node = [&]() -> SceneNode& { return Require(FindNodeByRuntimeId(_scene->GetRootNode(), id)); };

        ASSERT_TRUE(_history.RenameNode(*_scene, node(), "Ab"_intern, "name"));
        ASSERT_TRUE(_history.RenameNode(*_scene, node(), "Abc"_intern, "name"));
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 1u);
        _history.SealStep();
        ASSERT_TRUE(_history.SetNodeLayer(*_scene, node(), 3, "layer"));
        ASSERT_TRUE(_history.SetNodeLayer(*_scene, node(), 4, "layer"));
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 2u);
        // Back to where the gesture began: no step is left of it
        ASSERT_TRUE(_history.SetNodeLayer(*_scene, node(), 0, "layer"));
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 1u);

        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(node().GetName(), "A"_intern);
    }

    TEST_F(SceneEditHistoryTest, TheSceneIsDirtyAwayFromTheSavedPointAndAfterAChangeFromOutside) {
        EXPECT_FALSE(_history.IsDirty());
        ASSERT_TRUE(_history.RenameNode(*_scene, Node("A"), "Saved"_intern));
        EXPECT_TRUE(_history.IsDirty());
        _history.MarkSaved();
        EXPECT_FALSE(_history.IsDirty());
        _history.Undo(*_scene);
        EXPECT_TRUE(_history.IsDirty());
        _history.Redo(*_scene);
        EXPECT_FALSE(_history.IsDirty());

        const uint64_t version = _history.Version();
        _history.MarkChangedOutside();
        EXPECT_TRUE(_history.IsDirty());
        EXPECT_NE(_history.Version(), version);
        _history.Undo(*_scene);
        _history.Redo(*_scene);
        EXPECT_TRUE(_history.IsDirty()) << "no step takes an outside change back";
        _history.MarkSaved();
        EXPECT_FALSE(_history.IsDirty());

        // A push below the saved point drops the way back to it
        _history.Undo(*_scene);
        ASSERT_TRUE(_history.RenameNode(*_scene, Node("A"), "Else"_intern));
        _history.Undo(*_scene);
        EXPECT_TRUE(_history.IsDirty());
    }

    TEST_F(SceneEditHistoryTest, AStepWhoseNodeIsGoneIsDroppedAndTheSceneStaysDirty) {
        ASSERT_TRUE(_history.RenameNode(*_scene, Node("C"), "Doomed"_intern));
        ASSERT_TRUE(EditComponent(Transform("A"), [&] { MoveToX(Transform("A"), kMovedX); }));
        _history.MarkSaved();
        _scene->GetRootNode().RemoveChild(&Node("Doomed"));
        Node("A").RemoveComponent("TransformComponent"_intern);

        EXPECT_EQ(_history.Undo(*_scene), EditResult::StepDropped);
        EXPECT_EQ(_history.Undo(*_scene), EditResult::StepDropped);

        EXPECT_EQ(_history.GetSteps().GetStepCount(), 0u);
        EXPECT_TRUE(_history.IsDirty());
    }

    TEST_F(SceneEditHistoryTest, AnotherSceneClearsTheStepsAndKeepsTheUnsavedMark) {
        Scene& other = Require(_manager->GetSceneByName("Other"_intern));
        _history.Bind(other);
        EXPECT_FALSE(_history.IsDirty()) << "a clean history switches clean";
        ASSERT_TRUE(_history.RenameNode(*_scene, Node("A"), "Edited"_intern));

        EXPECT_EQ(_history.Undo(other), EditResult::NothingToDo);

        EXPECT_EQ(_history.GetSteps().GetStepCount(), 0u);
        EXPECT_TRUE(_history.IsDirty());
        EXPECT_EQ(Node("Edited").GetName(), "Edited"_intern);
        _history.MarkSaved();
        EXPECT_FALSE(_history.IsDirty());
    }

    TEST_F(SceneEditHistoryTest, SavingOneSceneLeavesTheOneThatWasLeftUnsavedAndNamedByALeave) {
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        history.Clear();
        EngineEnvironment::UseSceneManager(_manager);
        _manager->SetActiveScene("Main"_intern);
        const IntrusivePtr<SceneEditorWidget> editor = New<SceneEditorWidget>();
        XmlDeserializer config;
        ASSERT_TRUE(editor->Initialize(config));
        Scene& other = Require(_manager->GetSceneByName("Other"_intern));
        ASSERT_TRUE(history.RenameNode(*_scene, Node("A"), "Edited"_intern));

        // A switch that asks nothing, then a write of the scene now shown ahead of any call that binds the history to it
        _manager->SetActiveScene("Other"_intern);
        SceneEvents::SceneNodeEditedEvent::Emit(&other, &Require(FindNodeBelow(other.GetRootNode(), "Foreign")));
        EXPECT_TRUE(editor->GetInspected().dirty);
        SceneEvents::SceneSavedEvent::Emit(&other);

        EXPECT_FALSE(editor->GetInspected().dirty);
        EXPECT_TRUE(history.IsDirty());
        const Vector<String> asked = GetUnsavedEditIds(CoreManager::GetEditorDocuments(), history.IsDirty());
        ASSERT_EQ(asked.size(), 1u);
        EXPECT_EQ(asked[0], "scene:Main");
        const EditorUnsavedDocuments unsaved = CoreManager::GetEditorDocuments().CollectUnsaved();
        EXPECT_TRUE(unsaved.saveable.empty()) << "only the scene that is shown is saved";
        EXPECT_EQ(unsaved.blocked.size(), 1u);
        history.Bind(*_scene);
        EXPECT_TRUE(history.IsDirty());
    }

    TEST_F(SceneEditHistoryTest, ReadingOneSceneBackClearsItsMarkAlone) {
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        history.Clear();
        Scene& other = Require(_manager->GetSceneByName("Other"_intern));
        const SceneStateSnapshot main = SceneStateSnapshot::CaptureScene(*_manager, "Main"_intern);
        const SceneStateSnapshot second = SceneStateSnapshot::CaptureScene(*_manager, "Other"_intern);
        ASSERT_TRUE(history.RenameNode(*_scene, Node("A"), "Edited"_intern));
        ASSERT_TRUE(history.AddNode(other, "Added"_intern));

        ASSERT_TRUE(ReplaceSceneNodes(*_manager, "Other"_intern, second));
        EXPECT_TRUE(history.IsDirty()) << "the scene that was left is still unsaved";

        ASSERT_TRUE(ReplaceSceneNodes(*_manager, "Main"_intern, main));
        EXPECT_FALSE(history.IsDirty());
    }

    TEST_F(SceneEditHistoryTest, EachSceneThatWasLeftKeepsItsOwnUnsavedMark) {
        Scene& other = Require(_manager->GetSceneByName("Other"_intern));
        ASSERT_TRUE(_history.RenameNode(*_scene, Node("A"), "Edited"_intern));
        _history.Bind(other);
        EXPECT_TRUE(_history.IsDirty(*_scene));
        EXPECT_FALSE(_history.IsDirty(other));

        ASSERT_TRUE(_history.AddNode(other, "Added"_intern));
        const uint64_t version = _history.Version();
        _history.MarkSaved(*_scene);

        EXPECT_FALSE(_history.IsDirty(*_scene));
        EXPECT_TRUE(_history.IsDirty(other)) << "the steps of the bound scene are not saved by that";
        EXPECT_NE(_history.Version(), version);

        _history.MarkChangedOutside(*_scene);
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 1u) << "a mark of another scene drops no step";
        _history.Forget(*_scene);
        EXPECT_FALSE(_history.IsDirty(*_scene));
        EXPECT_TRUE(_history.IsDirty(other));
        _history.Forget(other);
        EXPECT_FALSE(_history.IsDirty());
    }

    TEST_F(SceneEditHistoryTest, ATrialKeepsTheMarksOfTheScenesThatWereLeft) {
        Scene& other = Require(_manager->GetSceneByName("Other"_intern));
        ASSERT_TRUE(_history.RenameNode(*_scene, Node("A"), "Edited"_intern));
        _history.Bind(other);

        _history.OpenTrial();
        ASSERT_TRUE(_history.AddNode(other, "Tried"_intern));
        EXPECT_TRUE(_history.IsDirty(*_scene));
        EXPECT_FALSE(_history.IsDirty(other)) << "what it was when the trial opened";
        _history.DropTrial();

        EXPECT_TRUE(_history.IsDirty(*_scene));
        EXPECT_FALSE(_history.IsDirty(other));

        // A save of the trial writes what the restore takes back
        _history.OpenTrial();
        _history.MarkSaved(*_scene);
        _history.MarkSaved(other);
        _history.DropTrial();
        EXPECT_TRUE(_history.IsDirty(*_scene));
        EXPECT_TRUE(_history.IsDirty(other));
    }

    TEST_F(SceneEditHistoryTest, AnEditOpenAcrossASceneSwitchIsDropped) {
        Scene& other = Require(_manager->GetSceneByName("Other"_intern));
        IComponent* const components[] = {&Transform("A")};
        _history.BeginEdit(*_scene, _capture, components);
        MoveToX(Transform("A"), kMovedX);

        EXPECT_FALSE(_history.CommitEdit(other, _capture, "Late"));

        EXPECT_EQ(_history.GetSteps().GetStepCount(), 0u);
    }

    TEST_F(SceneEditHistoryTest, EachUndoAndRedoTellsWhatItTouched) {
        const AppliedLog log;
        const uint64_t id = Node("B").GetRuntimeId();
        ASSERT_TRUE(_history.RenameNode(*_scene, Node("B"), "Box"_intern));
        ASSERT_TRUE(_history.RemoveNode(*_scene, Node("Box")));
        EXPECT_EQ(log.count, 0) << "an edit that is made tells nobody";

        _history.Undo(*_scene);
        EXPECT_EQ(log.count, 1);
        EXPECT_EQ(log.node, id);
        EXPECT_TRUE(log.treeChanged);
        _history.Undo(*_scene);
        EXPECT_EQ(log.node, id);
        EXPECT_FALSE(log.treeChanged);
        _history.Undo(*_scene);
        EXPECT_EQ(log.count, 2) << "nothing to undo";

        _history.JumpTo(*_scene, 2);
        EXPECT_EQ(log.count, 3) << "once for the whole jump";
        EXPECT_EQ(log.node, 0u) << "the last step took the node out";
        EXPECT_TRUE(log.treeChanged);
    }

    TEST_F(SceneEditHistoryTest, ARectThatDiffersFromTheSavedPointIsNamed) {
        MovePanel(10.0f);
        EXPECT_EQ(UnsavedRects(), Vector<IntrusivePtr<UIElement>>{IntrusivePtr<UIElement>(&Panel())});
        _history.MarkSaved();
        EXPECT_TRUE(UnsavedRects().empty());

        _history.Undo(*_scene);
        EXPECT_EQ(UnsavedRects().size(), 1u) << "undone below the save";
        _history.Redo(*_scene);
        EXPECT_TRUE(UnsavedRects().empty());

        MovePanel(20.0f);
        MovePanel(10.0f);
        EXPECT_TRUE(UnsavedRects().empty()) << "moved and moved back";
        ASSERT_TRUE(EditComponent(Canvas(), [&] { Panel().color = UIColor{1, 2, 3, 4}; }));
        EXPECT_TRUE(UnsavedRects().empty()) << "no rect changed";
    }

    TEST_F(SceneEditHistoryTest, ARectOfACanvasThatCameBackIsNamedWithItsNewElement) {
        const UIRectSpec loaded = Panel().style.rect;
        MovePanel(10.0f);
        const IntrusivePtr<UIElement> old(&Panel());
        ASSERT_TRUE(_history.RemoveNode(*_scene, Node("Hud")));
        EXPECT_TRUE(UnsavedRects().empty()) << "the element is not in the scene";

        _history.Undo(*_scene);

        const Vector<IntrusivePtr<UIElement>> rects = UnsavedRects();
        ASSERT_EQ(rects.size(), 1u);
        EXPECT_NE(rects.front(), old);
        EXPECT_EQ(rects.front().Get(), &Panel());
        // And the older step finds the element of the new canvas
        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(Panel().style.rect, loaded);
    }

    TEST_F(SceneEditHistoryTest, WithNoSavedPointEveryChangedRectIsNamed) {
        MovePanel(10.0f);
        _history.MarkSaved();
        _history.Undo(*_scene);
        // Drops the tail that holds the saved point
        ASSERT_TRUE(_history.RenameNode(*_scene, Node("A"), "Else"_intern));
        EXPECT_TRUE(UnsavedRects().empty()) << "no step that is left changed a rect";

        MovePanel(30.0f);
        MovePanel(0.0f);

        EXPECT_EQ(UnsavedRects().size(), 1u);
        _history.Undo(*_scene);
        _history.Undo(*_scene);
        EXPECT_EQ(UnsavedRects().size(), 1u) << "from the redo tail too";
    }

    TEST_F(SceneEditHistoryTest, AnElementAddedDuringAnEditCannotBeTakenBack) {
        EXPECT_FALSE(EditComponent(Canvas(), [&] { Canvas().GetRoot().AddChild("Late"_intern); }));

        EXPECT_EQ(_history.GetSteps().GetStepCount(), 0u);
        EXPECT_TRUE(_history.IsDirty());
    }

    TEST_F(SceneEditHistoryTest, BeginningTheSameEditAgainAllocatesNothing) {
        IComponent* const components[] = {&Transform("A"), &Require(Node("B1").GetComponent<QuadRendererComponent>())};
        _history.BeginEdit(*_scene, _capture, components);

        ExpectNoAllocations([&] { _history.BeginEdit(*_scene, _capture, components); });
    }

    // -------------------------------------------------------------------------
    // The trial
    // -------------------------------------------------------------------------

    TEST_F(SceneEditHistoryTest, ATrialIsThrownAwayAndTheStepsBeforeItStillApplyToTheRestoredScene) {
        const String start = Written();
        ASSERT_TRUE(_history.RenameNode(*_scene, Node("A"), "Edited"_intern));
        _history.MarkSaved();
        ASSERT_TRUE(EditComponent(Transform("Edited"), [&] { MoveToX(Transform("Edited"), kMovedX); }));
        const String edited = Written();
        const SceneStateSnapshot snapshot = SceneStateSnapshot::Capture(*_manager);

        _history.OpenTrial();
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 0u);
        ASSERT_TRUE(_history.RemoveNode(*_scene, Node("B")));
        ASSERT_TRUE(EditComponent(Transform("Edited"), [&] { MoveToY(Transform("Edited"), kMovedX); }));
        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied) << "a trial has steps of its own";
        ASSERT_TRUE(snapshot.Restore(*_manager));
        _history.DropTrial();

        EXPECT_EQ(_history.GetSteps().GetStepCount(), 2u);
        EXPECT_EQ(_history.GetSteps().GetPosition(), 2u);
        EXPECT_FALSE(_history.GetSteps().CanRedo());
        EXPECT_TRUE(_history.IsDirty());
        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_FALSE(_history.IsDirty()) << "the saved point came back";
        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(Written(), start);
        ASSERT_EQ(_history.JumpTo(*_scene, 2), EditResult::Applied);
        EXPECT_EQ(Written(), edited);
    }

    TEST_F(SceneEditHistoryTest, InATrialIsDirtyAnswersWhatItWasWhenTheTrialOpened) {
        _history.OpenTrial();
        ASSERT_TRUE(_history.RenameNode(*_scene, Node("A"), "Tried"_intern));
        _history.MarkChangedOutside();
        EXPECT_FALSE(_history.IsDirty());
        _history.DropTrial();
        EXPECT_FALSE(_history.IsDirty());

        _history.MarkChangedOutside();
        _history.OpenTrial();
        _history.Bind(Require(_manager->GetSceneByName("Other"_intern)));
        EXPECT_TRUE(_history.IsDirty());
        _history.DropTrial();
        EXPECT_TRUE(_history.IsDirty());
    }

    TEST_F(SceneEditHistoryTest, ASaveInATrialLeavesWhatComesBackUnsaved) {
        ASSERT_TRUE(_history.RenameNode(*_scene, Node("A"), "Edited"_intern));
        _history.MarkSaved();
        _history.OpenTrial();
        _history.MarkSaved();

        _history.DropTrial();

        EXPECT_TRUE(_history.IsDirty()) << "the file holds the state of the trial";
        _history.Undo(*_scene);
        _history.Redo(*_scene);
        EXPECT_TRUE(_history.IsDirty());
    }

    TEST_F(SceneEditHistoryTest, TheVersionNeverRepeatsAcrossATrial) {
        uint64_t last = _history.Version();
        const auto expectMoved = [&](const char* what) {
            EXPECT_GT(_history.Version(), last) << what;
            last = _history.Version();
        };
        ASSERT_TRUE(_history.RenameNode(*_scene, Node("A"), "One"_intern));
        expectMoved("an edit");
        ASSERT_TRUE(_history.RenameNode(*_scene, Node("One"), "Two"_intern));
        expectMoved("another");
        _history.OpenTrial();
        expectMoved("the trial opens");
        ASSERT_TRUE(_history.RenameNode(*_scene, Node("Two"), "Three"_intern));
        expectMoved("an edit in the trial");
        _history.DropTrial();
        expectMoved("the trial ends");
        _history.Undo(*_scene);
        expectMoved("an undo after it");
    }

    // -------------------------------------------------------------------------
    // Elements of a list of a component
    // -------------------------------------------------------------------------

    TEST_F(SceneEditHistoryTest, AnElementOfACanvasGoesInAsAStepAndTheShownTreeFollows) {
        Canvas().GetRoot().AddChild("Code"_intern);
        _history.MarkSaved();
        const String start = Written();
        MovePanel(30.0f);
        const String moved = Written();

        const auto inserted = _history.InsertListElement(*_scene, Canvas(), "elements", size_t{0}, "UIElement");
        ASSERT_TRUE(inserted.has_value()) << inserted.error().message.c_str();
        const String after = Written();
        const auto expectShown = [this](size_t authored) {
            const Vector<IntrusivePtr<UIElement>>& shown = Canvas().GetRoot().children;
            ASSERT_EQ(Canvas()._elements.size(), authored);
            ASSERT_EQ(shown.size(), authored + 1);
            for (size_t i = 0; i < authored; ++i) {
                EXPECT_EQ(shown[i], Canvas()._elements[i]) << i;
            }
            EXPECT_EQ(Back(shown)->name, "Code"_intern) << "an element that code added stays";
        };
        expectShown(2);

        EXPECT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(Written(), moved);
        expectShown(1);
        EXPECT_EQ(_history.Undo(*_scene), EditResult::Applied) << "the field step of the element that had moved to another position";
        EXPECT_EQ(Written(), start);
        EXPECT_FALSE(_history.IsDirty());

        EXPECT_EQ(_history.Redo(*_scene), EditResult::Applied);
        EXPECT_EQ(_history.Redo(*_scene), EditResult::Applied);
        EXPECT_EQ(Written(), after);
        expectShown(2);
        EXPECT_TRUE(_history.IsDirty());

        ASSERT_TRUE(_history.RemoveListElement(*_scene, Canvas(), "elements", 1).has_value());
        expectShown(1);
        EXPECT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(Written(), after);
        expectShown(2);
        ASSERT_EQ(Canvas()._elements.size(), 2u);
        EXPECT_EQ(Canvas()._elements[1]->name, "Panel"_intern);
    }

    TEST_F(SceneEditHistoryTest, ARemovedElementComesBackWithItsFieldsComponentsAndChildren) {
        _history.MarkSaved();
        const String start = Written();
        const auto insert = [this](StringView path, StringView type) {
            const auto result = _history.InsertListElement(*_scene, Canvas(), path, {}, type);
            ASSERT_TRUE(result.has_value()) << result.error().message.c_str();
        };
        insert("elements[0].children", "UIElement");
        insert("elements[0].children[0].children", "UIElement");
        insert("elements[0].children[0].components", "HistoryListPart");
        // A list of values below an element is a change of a field
        insert("elements[0].children[0].components[0].marks", {});
        ASSERT_TRUE(EditComponent(Canvas(), [&] {
            UIElement& child = Require(At(Panel().children, 0));
            child.name = "Child"_intern;
            child.opacity = 0.5f;
        }));
        const String full = Written();
        ASSERT_NE(full.find("HistoryListPart"), String::npos) << full.c_str();

        ASSERT_TRUE(_history.RemoveListElement(*_scene, Canvas(), "elements", 0).has_value());
        EXPECT_TRUE(Canvas().GetRoot().children.empty());
        const String empty = Written();
        // The canvas itself comes back as new objects, which the steps before still reach
        ASSERT_TRUE(_history.RemoveNode(*_scene, Node("Hud")));
        EXPECT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(Written(), empty);
        EXPECT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(Written(), full);
        EXPECT_EQ(_history.Redo(*_scene), EditResult::Applied);
        EXPECT_EQ(Written(), empty);

        EXPECT_EQ(_history.JumpTo(*_scene, 0), EditResult::Applied);
        EXPECT_EQ(Written(), start);
        EXPECT_FALSE(_history.IsDirty());
        // Up to the state ahead of the removal
        EXPECT_EQ(_history.JumpTo(*_scene, _history.GetSteps().GetStepCount() - 2), EditResult::Applied);
        EXPECT_EQ(Written(), full);
        EXPECT_TRUE(_history.IsDirty());

        ASSERT_TRUE(_history.RemoveListElement(*_scene, Canvas(), "elements[0].children[0].components", 0).has_value());
        EXPECT_EQ(Written().find("HistoryListPart"), String::npos);
        EXPECT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(Written(), full);
    }

    TEST_F(SceneEditHistoryTest, TheVariantsOfACanvasAreInsertedAndRemovedAsSteps) {
        _history.MarkSaved();
        const String start = Written();
        ASSERT_TRUE(_history.InsertListElement(*_scene, Canvas(), "variants").has_value());
        const String one = Written();
        EXPECT_EQ(Canvas()._variants.size(), 1u);
        ASSERT_TRUE(_history.RemoveListElement(*_scene, Canvas(), "variants", 0).has_value());
        EXPECT_EQ(Written(), start);

        EXPECT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(Written(), one);
        EXPECT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(Written(), start);
        EXPECT_FALSE(_history.IsDirty());
        EXPECT_EQ(_history.Redo(*_scene), EditResult::Applied);
        EXPECT_EQ(Written(), one);
    }

    TEST_F(SceneEditHistoryTest, AGroupOfEditsIsOneStep) {
        _history.MarkSaved();
        const String start = Written();

        _history.BeginGroup(*_scene, "Several");
        ASSERT_TRUE(_history.MoveNode(*_scene, Node("A"), &Node("B"), 1));
        ASSERT_TRUE(_history.RenameNode(*_scene, Node("C"), "Renamed"_intern, "name"));
        ASSERT_TRUE(EditComponent(Transform("A"), [&] { MoveToX(Transform("A"), kMovedX); }, "drag"));
        ASSERT_TRUE(_history.InsertListElement(*_scene, Canvas(), "elements[0].children", {}, "UIElement").has_value());
        ASSERT_TRUE(EditComponent(Canvas(), [&] { Panel().children.front()->name = "Inner"_intern; }));
        ASSERT_TRUE(_history.AddComponent(*_scene, Node("A"), New<QuadRendererComponent>()));
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 0u);
        EXPECT_EQ(_history.Undo(*_scene), EditResult::NothingToDo) << "the group is open";
        ASSERT_TRUE(_history.EndGroup());
        const String end = Written();

        ASSERT_EQ(_history.GetSteps().GetStepCount(), 1u);
        EXPECT_EQ(_history.GetSteps().GetLabel(0), "Several");
        EXPECT_TRUE(_history.IsDirty());
        for (int32_t round = 0; round < 2; ++round) {
            ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
            EXPECT_EQ(Written(), start);
            EXPECT_FALSE(_history.IsDirty());
            ASSERT_EQ(_history.Redo(*_scene), EditResult::Applied);
            EXPECT_EQ(Written(), end);
            EXPECT_TRUE(_history.IsDirty());
        }
        // The next edit of a gesture of the group joins nothing
        ASSERT_TRUE(EditComponent(Transform("A"), [&] { MoveToX(Transform("A"), 0.0f); }, "drag"));
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 2u);
    }

    TEST_F(SceneEditHistoryTest, AStepHasTheAuthorTheSourceGaveWhenItWasPushed) {
        ASSERT_TRUE(_history.RenameNode(*_scene, Node("B2"), "B3"_intern));
        EXPECT_EQ(_history.GetSteps().GetStep(0).author, "") << "no source, no author";

        String author = "tool";
        _history.SetAuthorSource([&author] { return author; });
        ASSERT_TRUE(_history.RenameNode(*_scene, Node("B"), "Bb"_intern));
        author = "other";
        ASSERT_TRUE(EditComponent(Transform("A"), [&] { MoveToX(Transform("A"), kMovedX); }));
        EXPECT_EQ(_history.GetSteps().GetStep(1).author, "tool");
        EXPECT_EQ(_history.GetSteps().GetStep(2).author, "other");

        author = "first";
        _history.BeginGroup(*_scene, "Several");
        ASSERT_TRUE(_history.RenameNode(*_scene, Node("C"), "Cc"_intern));
        author = "second";
        ASSERT_TRUE(_history.AddComponent(*_scene, Node("A"), New<QuadRendererComponent>()));
        ASSERT_TRUE(_history.EndGroup());
        ASSERT_EQ(_history.GetSteps().GetStepCount(), 4u);
        EXPECT_EQ(_history.GetSteps().GetStep(3).author, "first");
    }

    TEST_F(SceneEditHistoryTest, TheAuthorSourceSurvivesATrialAndAClear) {
        _history.SetAuthorSource([] { return String("tool"); });
        _history.OpenTrial();
        ASSERT_TRUE(_history.RenameNode(*_scene, Node("A"), "Ab"_intern));
        EXPECT_EQ(_history.GetSteps().GetStep(0).author, "tool");
        _history.DropTrial();
        ASSERT_TRUE(_history.RenameNode(*_scene, Node("B"), "Bb"_intern));
        EXPECT_EQ(_history.GetSteps().GetStep(0).author, "tool");

        _history.Clear();
        _history.Bind(*_scene);
        ASSERT_TRUE(_history.RenameNode(*_scene, Node("C"), "Cc"_intern));
        EXPECT_EQ(_history.GetSteps().GetStep(0).author, "tool");
    }

    TEST_F(SceneEditHistoryTest, OnlyAPersonsEditInsideAnAgentsGroupMarksTheStepMixed) {
        String author = "agent";
        _history.SetAuthorSource([&author] { return author; });
        const auto group = [&](StringView opener, StringView joiner, const char* node, PoolString name) {
            author = String(opener);
            _history.BeginGroup(*_scene, "Group");
            EXPECT_TRUE(_history.SetNodeLayer(*_scene, Node(node), Node(node).GetLayer() + 1));
            author = String(joiner);
            EXPECT_TRUE(_history.RenameNode(*_scene, Node(node), name));
            EXPECT_TRUE(_history.EndGroup());
            return _history.GetSteps().GetStep(_history.GetSteps().GetStepCount() - 1).mixed;
        };

        EXPECT_FALSE(group("agent", "agent", "A", "A1"_intern));
        EXPECT_FALSE(group("agent", "other agent", "A1", "A2"_intern));
        EXPECT_FALSE(group("editor", "editor", "A2", "A3"_intern)) << "the person's own group";
        EXPECT_TRUE(group("agent", "editor", "A3", "A4"_intern));
        EXPECT_TRUE(group("agent", "console", "A4", "A5"_intern));
    }

    TEST_F(SceneEditHistoryTest, TheStructuralStepsSayWhichNodeTheyAreAboutAlsoWhenItIsGone) {
        const uint64_t id = Node("C").GetRuntimeId();
        const auto describe = [this](size_t step) {
            EditDescription description;
            _history.GetSteps().GetStep(step).commands.front()->Describe(description);
            return description;
        };

        ASSERT_TRUE(_history.RenameNode(*_scene, Node("C"), "Cc"_intern));
        const EditDescription renamed = describe(0);
        EXPECT_EQ(renamed.node, id);
        ASSERT_EQ(renamed.changes.size(), 1u);
        EXPECT_EQ(renamed.changes[0].before, "C");
        EXPECT_EQ(renamed.changes[0].after, "Cc");

        IntrusivePtr<SceneNode> added = _history.AddNode(*_scene, "New"_intern);
        ASSERT_TRUE(added);
        const uint64_t addedId = added->GetRuntimeId();
        ASSERT_TRUE(_history.RemoveNode(*_scene, *added));
        const EditDescription addition = describe(1);
        const EditDescription removal = describe(2);
        EXPECT_EQ(addition.action, EditAction::Add);
        EXPECT_EQ(removal.action, EditAction::Remove);
        EXPECT_EQ(removal.node, addedId);
        EXPECT_EQ(removal.name, "New");
    }

    TEST_F(SceneEditHistoryTest, ItIsBoundToTheSceneItWasLastGivenOnly) {
        Scene* const other = _manager->GetSceneByName("Other"_intern);
        ASSERT_NE(other, nullptr);
        EXPECT_TRUE(_history.IsBoundTo(*_scene));
        EXPECT_FALSE(_history.IsBoundTo(*other));
        _history.Bind(*other);
        EXPECT_TRUE(_history.IsBoundTo(*other));
        EXPECT_FALSE(_history.IsBoundTo(*_scene));
        _history.Clear();
        EXPECT_FALSE(_history.IsBoundTo(*_scene));
    }

    TEST_F(SceneEditHistoryTest, AGroupWithNothingInItRecordsNothingAndKeepsTheRedoTail) {
        ASSERT_TRUE(_history.RenameNode(*_scene, Node("A"), "Ab"_intern));
        _history.MarkSaved();
        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        const uint64_t version = _history.Version();

        _history.BeginGroup(*_scene, "Nothing");
        EXPECT_FALSE(_history.RenameNode(*_scene, Node("A"), "A"_intern));
        EXPECT_FALSE(EditComponent(Transform("A"), [] {}));
        EXPECT_FALSE(_history.EndGroup());

        EXPECT_EQ(_history.Version(), version);
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 1u);
        EXPECT_EQ(_history.Redo(*_scene), EditResult::Applied);
        EXPECT_FALSE(_history.IsDirty());
        EXPECT_FALSE(_history.EndGroup()) << "none is open";
    }

    TEST_F(SceneEditHistoryTest, AGroupInATrialStaysInTheTrial) {
        ASSERT_TRUE(_history.RenameNode(*_scene, Node("A"), "Before"_intern));
        _history.OpenTrial();
        const String start = Written();

        _history.BeginGroup(*_scene, "In the trial");
        ASSERT_TRUE(_history.SetNodeLayer(*_scene, Node("B"), 7));
        ASSERT_TRUE(_history.RemoveNode(*_scene, Node("C")));
        ASSERT_TRUE(_history.EndGroup());
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 1u);
        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(Written(), start);

        _history.DropTrial();
        ASSERT_EQ(_history.GetSteps().GetStepCount(), 1u);
        EXPECT_EQ(_history.GetSteps().GetLabel(0), "Rename to Before");
    }

    // -------------------------------------------------------------------------
    // The rollback of a group, its bookkeeping and the ends it can meet
    // -------------------------------------------------------------------------

    TEST_F(SceneEditHistoryTest, ARollbackRestoresTheSceneAndLeavesNoStepAndTheRedoTail) {
        ASSERT_TRUE(_history.RenameNode(*_scene, Node("A"), "Tail"_intern));
        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        const String start = Written();
        const uint64_t removedId = Node("B2").GetRuntimeId();
        const AppliedLog log;

        _history.BeginGroup(*_scene, "Several");
        ASSERT_TRUE(_history.MoveNode(*_scene, Node("A"), &Node("B"), 1));
        ASSERT_TRUE(EditComponent(Transform("A"), [&] { MoveToX(Transform("A"), kMovedX); }));
        ASSERT_TRUE(_history.InsertListElement(*_scene, Canvas(), "elements[0].children", {}, "UIElement").has_value());
        ASSERT_TRUE(_history.SetNodeLayer(*_scene, Node("B"), 7));
        ASSERT_TRUE(_history.RemoveNode(*_scene, Node("B2")));
        ASSERT_TRUE(_history.AddNode(*_scene, "New"_intern));
        ASSERT_NE(Written(), start);

        EXPECT_EQ(_history.RollbackGroup(*_scene), EditResult::Applied);

        EXPECT_EQ(Written(), start);
        EXPECT_EQ(Node("B2").GetRuntimeId(), removedId);
        EXPECT_EQ(log.count, 1);
        EXPECT_EQ(_history.GetOpenGroup(), nullptr);
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 1u);
        EXPECT_EQ(_history.GetSteps().GetPosition(), 0u);
        EXPECT_FALSE(_history.IsDirty());
        EXPECT_EQ(_history.Redo(*_scene), EditResult::Applied) << "the redo tail is as it was";
        EXPECT_EQ(Node("Tail").GetName(), "Tail"_intern);
    }

    TEST_F(SceneEditHistoryTest, AGroupWithNothingInItIsClosedByARollbackAndAnotherSceneKeepsIt) {
        Scene& other = Require(_manager->GetSceneByName("Other"_intern));
        _history.BeginGroup(*_scene, "Open");
        EXPECT_EQ(_history.RollbackGroup(other), EditResult::NothingToDo);
        EXPECT_NE(_history.GetOpenGroup(), nullptr) << "a group of another scene stays";

        EXPECT_EQ(_history.RollbackGroup(*_scene), EditResult::NothingToDo);

        EXPECT_EQ(_history.GetOpenGroup(), nullptr);
        EXPECT_FALSE(_history.IsDirty());
        EXPECT_EQ(_history.RollbackGroup(*_scene), EditResult::NothingToDo);
    }

    TEST_F(SceneEditHistoryTest, TheUnsavedMarkAndTheVersionFollowTheGroup) {
        uint64_t last = _history.Version();
        _history.BeginGroup(*_scene, "Some");
        EXPECT_FALSE(_history.IsDirty());
        EXPECT_EQ(_history.Version(), last);

        ASSERT_TRUE(_history.RenameNode(*_scene, Node("A"), "One"_intern));
        EXPECT_TRUE(_history.IsDirty());
        EXPECT_GT(_history.Version(), last) << "the first command";
        last = _history.Version();
        ASSERT_TRUE(_history.RenameNode(*_scene, Node("C"), "Two"_intern));
        ASSERT_TRUE(_history.EndGroup());
        EXPECT_GT(_history.Version(), last) << "the group ends";
        EXPECT_TRUE(_history.IsDirty());

        _history.BeginGroup(*_scene, "Taken back");
        ASSERT_TRUE(_history.RenameNode(*_scene, Node("B"), "Three"_intern));
        last = _history.Version();
        ASSERT_EQ(_history.RollbackGroup(*_scene), EditResult::Applied);
        EXPECT_GT(_history.Version(), last) << "the group is taken back";
        EXPECT_TRUE(_history.IsDirty()) << "the committed step is still unsaved";
        _history.MarkSaved();
        EXPECT_FALSE(_history.IsDirty());
    }

    TEST_F(SceneEditHistoryTest, AGroupHasTheLabelTheAuthorAndTheOwnerOfItsOpener) {
        String author = "opener";
        _history.SetAuthorSource([&author] { return author; });

        EXPECT_EQ(_history.GetOpenGroup(), nullptr);
        _history.BeginGroup(*_scene, "Mine", 7);
        author = "first editor";
        ASSERT_TRUE(_history.RenameNode(*_scene, Node("A"), "One"_intern));

        const SceneEditHistory::OpenGroup* const group = _history.GetOpenGroup();
        ASSERT_NE(group, nullptr);
        EXPECT_EQ(group->label, "Mine");
        EXPECT_EQ(group->author, "opener");
        EXPECT_EQ(group->owner, 7u);
        EXPECT_EQ(group->GetEditCount(), 1u);

        ASSERT_TRUE(_history.EndGroup());
        EXPECT_EQ(_history.GetSteps().GetStep(0).author, "opener");
    }

    TEST_F(SceneEditHistoryTest, AGroupOpenedInsideAGroupJoinsItAndOnlyTheOutermostEndsIt) {
        _history.BeginGroup(*_scene, "Outer", 3);
        ASSERT_TRUE(_history.RenameNode(*_scene, Node("A"), "One"_intern));

        _history.BeginGroup(*_scene, "Inner", 4);
        EXPECT_FALSE(_history.EndGroup()) << "no edit was added inside";
        _history.BeginGroup(*_scene, "Inner", 4);
        ASSERT_TRUE(_history.RenameNode(*_scene, Node("C"), "Two"_intern));
        EXPECT_EQ(_history.RollbackGroup(*_scene), EditResult::NothingToDo) << "not from inside";
        EXPECT_TRUE(_history.EndGroup());

        const SceneEditHistory::OpenGroup* const group = _history.GetOpenGroup();
        ASSERT_NE(group, nullptr);
        EXPECT_EQ(group->label, "Outer");
        EXPECT_EQ(group->owner, 3u);
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 0u);
        EXPECT_TRUE(_history.EndGroup());
        ASSERT_EQ(_history.GetSteps().GetStepCount(), 1u);
        EXPECT_EQ(_history.GetSteps().GetLabel(0), "Outer");
    }

    TEST_F(SceneEditHistoryTest, ASaveInsideAGroupLeavesTheSceneUnsavedWhateverEndsTheGroup) {
        const String start = Written();
        _history.BeginGroup(*_scene, "Saved inside");
        ASSERT_TRUE(_history.RenameNode(*_scene, Node("A"), "One"_intern));
        _history.MarkSaved();
        EXPECT_TRUE(_history.IsDirty()) << "the group is open";
        ASSERT_EQ(_history.RollbackGroup(*_scene), EditResult::Applied);
        EXPECT_EQ(Written(), start);
        EXPECT_TRUE(_history.IsDirty()) << "the file holds what the rollback took back";

        _history.MarkSaved();
        EXPECT_FALSE(_history.IsDirty());
        _history.BeginGroup(*_scene, "Saved inside");
        ASSERT_TRUE(_history.RenameNode(*_scene, Node("A"), "One"_intern));
        _history.MarkSaved();
        ASSERT_TRUE(_history.EndGroup());
        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_TRUE(_history.IsDirty()) << "the saved point is no state of the steps";
    }

    TEST_F(SceneEditHistoryTest, ABindToAnotherSceneDropsTheGroupAndMarksTheSceneChanged) {
        Scene& other = Require(_manager->GetSceneByName("Other"_intern));
        _history.BeginGroup(*_scene, "Dropped");
        _history.Bind(other);
        EXPECT_EQ(_history.GetOpenGroup(), nullptr);
        EXPECT_FALSE(_history.IsDirty()) << "an empty group leaves nothing";

        _history.BeginGroup(other, "Dropped");
        ASSERT_TRUE(_history.AddNode(other, "Added"_intern));
        const uint64_t version = _history.Version();
        _history.Bind(*_scene);

        EXPECT_EQ(_history.GetOpenGroup(), nullptr);
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 0u);
        EXPECT_TRUE(_history.IsDirty());
        EXPECT_NE(_history.Version(), version);
        EXPECT_FALSE(_history.EndGroup());
    }

    TEST_F(SceneEditHistoryTest, ADropOfTheStepsDropsTheGroupAndMarksTheSceneChanged) {
        _history.BeginGroup(*_scene, "Dropped");
        ASSERT_TRUE(_history.RenameNode(*_scene, Node("A"), "One"_intern));

        _history.DropSteps();

        EXPECT_EQ(_history.GetOpenGroup(), nullptr);
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 0u);
        EXPECT_TRUE(_history.IsDirty());
        EXPECT_FALSE(_history.EndGroup());
    }

    TEST_F(SceneEditHistoryTest, ATrialEndsAGroupWhereItOpensAndWhereItEnds) {
        _history.BeginGroup(*_scene, "Before the trial");
        ASSERT_TRUE(_history.RenameNode(*_scene, Node("A"), "One"_intern));
        _history.OpenTrial();
        EXPECT_EQ(_history.GetOpenGroup(), nullptr);
        EXPECT_FALSE(_history.EndGroup());

        _history.BeginGroup(*_scene, "In the trial");
        ASSERT_TRUE(_history.RenameNode(*_scene, Node("B"), "Tried"_intern));
        _history.DropTrial();

        EXPECT_EQ(_history.GetOpenGroup(), nullptr);
        ASSERT_EQ(_history.GetSteps().GetStepCount(), 1u);
        EXPECT_EQ(_history.GetSteps().GetLabel(0), "Before the trial");
    }

    TEST_F(SceneEditHistoryTest, ARollbackInATrialStaysInTheTrial) {
        const String start = Written();
        _history.OpenTrial();
        _history.BeginGroup(*_scene, "Tried");
        ASSERT_TRUE(_history.RenameNode(*_scene, Node("A"), "One"_intern));

        EXPECT_EQ(_history.RollbackGroup(*_scene), EditResult::Applied);

        EXPECT_EQ(Written(), start);
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 0u);
        _history.DropTrial();
        EXPECT_FALSE(_history.IsDirty());
    }

    TEST_F(SceneEditHistoryTest, ACommandThatNoLongerFitsIsDroppedAndTheRestIsTakenBack) {
        _history.BeginGroup(*_scene, "Several");
        ASSERT_TRUE(_history.RenameNode(*_scene, Node("C"), "Doomed"_intern));
        ASSERT_TRUE(_history.SetNodeLayer(*_scene, Node("B"), 7));
        _scene->GetRootNode().RemoveChild(&Node("Doomed"));

        EXPECT_EQ(_history.RollbackGroup(*_scene), EditResult::StepDropped);

        EXPECT_EQ(Node("B").GetLayer(), 2);
        EXPECT_EQ(_history.GetOpenGroup(), nullptr);
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 0u);
    }

    TEST_F(SceneEditHistoryTest, AComponentGoesInAtItsPlace) {
        const String start = Written();
        IntrusivePtr<IComponent> quad = New<QuadRendererComponent>();

        ASSERT_TRUE(_history.InsertComponent(*_scene, Node("A"), quad, 1));
        const String end = Written();
        EXPECT_EQ(Node("A").GetComponents()[1], quad);
        EXPECT_FALSE(_history.InsertComponent(*_scene, Node("A"), New<TransformComponent>(), 0)) << "the node holds the type";
        EXPECT_FALSE(_history.InsertComponent(*_scene, Node("C"), quad, 0)) << "it has a node";
        ASSERT_EQ(_history.GetSteps().GetStepCount(), 1u);

        for (int32_t round = 0; round < 2; ++round) {
            ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
            EXPECT_EQ(Written(), start);
            ASSERT_EQ(_history.Redo(*_scene), EditResult::Applied);
            EXPECT_EQ(Written(), end);
        }
    }

    TEST_F(SceneEditHistoryTest, AnElementOfACanvasMadeOfDataGoesInAsAStep) {
        const String start = Written();
        JsonDeserializer data;
        ASSERT_TRUE(data.Load(R"({"type":"UIElement","enabled":true,"name":"Made","components":[{"type":"HistoryListPart","enabled":true,"marks":[{"value":4}]}]})"));

        const auto element = _history.InsertLoadedListElement(*_scene, Canvas(), "elements", 0, data);
        ASSERT_TRUE(element.has_value()) << element.error().message.c_str();
        EXPECT_FALSE(data.HasErrors()) << data.GetErrors().front().errorMessage.c_str();
        ASSERT_EQ(Canvas().GetRoot().children.size(), 2u);
        EXPECT_EQ(Canvas().GetRoot().children.front()->name, "Made"_intern);

        const char* const part = R"({"type":"HistoryListPart","enabled":true,"marks":[]})";
        ASSERT_TRUE(data.Load(part));
        ASSERT_TRUE(_history.InsertLoadedListElement(*_scene, Canvas(), "elements[1].components", {}, data).has_value());
        const String end = Written();
        ASSERT_EQ(_history.GetSteps().GetStepCount(), 2u);

        const auto expectRefused = [&](const std::expected<ListEditResult, PropertyError>& result, PropertyErrorCode code) {
            ASSERT_FALSE(result.has_value());
            EXPECT_EQ(result.error().code, code) << result.error().message.c_str();
            EXPECT_EQ(Written(), end);
            EXPECT_EQ(_history.GetSteps().GetStepCount(), 2u);
        };
        ASSERT_TRUE(data.Load(part));
        expectRefused(_history.InsertLoadedListElement(*_scene, Canvas(), "elements[1].components", {}, data), PropertyErrorCode::component_exists);
        ASSERT_TRUE(data.Load(R"({"type":"UIElement","enabled":false})"));
        expectRefused(_history.InsertLoadedListElement(*_scene, Canvas(), "elements", {}, data), PropertyErrorCode::type_mismatch);

        ASSERT_EQ(_history.JumpTo(*_scene, 0), EditResult::Applied);
        EXPECT_EQ(Written(), start);
        ASSERT_EQ(_history.JumpTo(*_scene, 2), EditResult::Applied);
        EXPECT_EQ(Written(), end);
    }

    TEST_F(SceneEditHistoryTest, ARefusedListEditChangesAndRecordsNothing) {
        ASSERT_TRUE(_history.InsertListElement(*_scene, Canvas(), "elements[0].components", {}, "HistoryListPart").has_value());
        _history.MarkSaved();
        const String before = Written();
        const size_t steps = _history.GetSteps().GetStepCount();
        const auto expectRefused = [&](const std::expected<ListEditResult, PropertyError>& result, PropertyErrorCode code) {
            ASSERT_FALSE(result.has_value());
            EXPECT_EQ(result.error().code, code) << result.error().message.c_str();
            EXPECT_EQ(Written(), before);
            EXPECT_EQ(_history.GetSteps().GetStepCount(), steps);
            EXPECT_FALSE(_history.IsDirty());
        };

        expectRefused(_history.InsertListElement(*_scene, Canvas(), "elements[0].components", {}, "HistoryListPart"), PropertyErrorCode::component_exists);
        expectRefused(_history.InsertListElement(*_scene, Canvas(), "elements", {}, "NoSuchElement"), PropertyErrorCode::unknown_type);
        expectRefused(_history.InsertListElement(*_scene, Canvas(), "elements[3].children", {}, "UIElement"), PropertyErrorCode::not_found);
        expectRefused(_history.RemoveListElement(*_scene, Canvas(), "elements[0].children", 0), PropertyErrorCode::out_of_range);
        expectRefused(_history.InsertListElement(*_scene, Canvas(), "elements[0]"), PropertyErrorCode::not_a_list);
        expectRefused(_history.InsertListElement(*_scene, Canvas(), "elements["), PropertyErrorCode::invalid_path);

        const IntrusivePtr<IComponent> loose = New<UICanvasComponent>();
        expectRefused(_history.InsertListElement(*_scene, *loose, "elements", {}, "UIElement"), PropertyErrorCode::not_found);
    }

    TEST_F(SceneEditHistoryTest, EachOfTheScriptsOfANodeIsAddedRemovedAndMovedInOneStep) {
        const auto check = [this](const char* what, const char* scripts, auto&& edit) {
            SCOPED_TRACE(what);
            const String before = Written();
            const size_t steps = _history.GetSteps().GetStepCount();
            edit();
            const String after = Written();
            EXPECT_EQ(ScriptsOfC(), scripts);
            ASSERT_EQ(_history.GetSteps().GetStepCount(), steps + 1);
            for (int32_t round = 0; round < 2; ++round) {
                ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
                EXPECT_EQ(Written(), before);
                ASSERT_EQ(_history.Redo(*_scene), EditResult::Applied);
                EXPECT_EQ(Written(), after);
            }
        };
        const String start = Written();

        check("add a", "a", [&] { ASSERT_TRUE(_history.AddComponent(*_scene, Node("C"), MakeScript("a"))); });
        check("add b", "ab", [&] { ASSERT_TRUE(_history.AddComponent(*_scene, Node("C"), MakeScript("b"))); });
        check("insert c", "cab", [&] { ASSERT_TRUE(_history.InsertComponent(*_scene, Node("C"), MakeScript("c"), 0)); });
        check("edit two", "dae", [&] {
            IComponent* const two[] = {&Script("C", 0), &Script("C", 2)};
            _history.BeginEdit(*_scene, _capture, two);
            Script("C", 0)._script = "assets/d.luau";
            Script("C", 2)._script = "assets/e.luau";
            ASSERT_TRUE(_history.CommitEdit(*_scene, _capture, "Edit"));
        });
        check("remove the middle one", "de", [&] { ASSERT_TRUE(_history.RemoveComponent(*_scene, Node("C"), Script("C", 1))); });
        check("move the last to the front", "ed", [&] { ASSERT_TRUE(_history.MoveComponent(*_scene, Node("C"), Script("C", 1), 0)); });
        check("in a group", "gfe", [&] {
            _history.BeginGroup(*_scene, "Group");
            EXPECT_TRUE(_history.AddComponent(*_scene, Node("C"), MakeScript("f")));
            EXPECT_TRUE(EditComponent(Script("C", 1), [&] { Script("C", 1)._script = "assets/g.luau"; }));
            EXPECT_TRUE(_history.MoveComponent(*_scene, Node("C"), Script("C", 1), 0));
            EXPECT_TRUE(EditComponent(Script("C", 2), [&] { Script("C", 2).SetEnabled(false); }));
            EXPECT_TRUE(_history.RemoveComponent(*_scene, Node("C"), Script("C", 1)));
            EXPECT_TRUE(_history.InsertComponent(*_scene, Node("C"), MakeScript("e"), Scene::kAppend));
            EXPECT_TRUE(_history.EndGroup());
        });
        EXPECT_FALSE(_history.MoveComponent(*_scene, Node("C"), Script("C", 2), Scene::kAppend)) << "it is the last already";

        const String end = Written();
        ASSERT_EQ(_history.JumpTo(*_scene, 0), EditResult::Applied);
        EXPECT_EQ(Written(), start);
        ASSERT_EQ(_history.JumpTo(*_scene, _history.GetSteps().GetStepCount()), EditResult::Applied);
        EXPECT_EQ(Written(), end);
    }

    TEST_F(SceneEditHistoryTest, TheJournalStillNamesAScriptWhenThoseBeforeItAreRemovedOrMoved) {
        for (const char* name : {"a", "b", "c"}) {
            ASSERT_TRUE(_history.AddComponent(*_scene, Node("C"), MakeScript(name)));
        }
        ASSERT_TRUE(EditComponent(Script("C", 2), [&] { Script("C", 2)._script = "assets/d.luau"; }));
        const uint64_t node = Node("C").GetRuntimeId();
        const EditJournal& journal = _history.GetJournal();
        const auto edited = [&](uint32_t ordinal) { return journal.Has(EditKey{node, ScriptComponent::GetStaticTypeName(), ordinal, {}, {}, "script"}); };
        const auto removed = [&](const char* name) {
            const PoolString identity = PoolString::Intern(Format("assets/{}.luau", name));
            return journal.Has(EditKey::OfComponentRemoved(node, ScriptComponent::GetStaticTypeName(), identity, 0));
        };
        const size_t keys = journal.Count();

        ASSERT_TRUE(_history.RemoveComponent(*_scene, Node("C"), Script("C", 0)));
        EXPECT_TRUE(edited(1) && !edited(2) && removed("a"));
        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_TRUE(edited(2) && !edited(1) && !removed("a"));
        EXPECT_EQ(journal.Count(), keys);
        ASSERT_EQ(_history.Redo(*_scene), EditResult::Applied);
        EXPECT_TRUE(edited(1) && !edited(2) && removed("a"));

        // The record of a removal names the script, whichever of two goes first
        ASSERT_TRUE(_history.RemoveComponent(*_scene, Node("C"), Script("C", 0)));
        EXPECT_TRUE(removed("a") && removed("b") && edited(0) && !edited(1));
        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);

        ASSERT_TRUE(_history.MoveComponent(*_scene, Node("C"), Script("C", 2), 0));
        EXPECT_TRUE(edited(0) && !edited(2));
        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_TRUE(edited(2) && !edited(0));

        ASSERT_TRUE(_history.InsertComponent(*_scene, Node("C"), MakeScript("e"), 0));
        EXPECT_TRUE(edited(3) && !edited(2));
        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_TRUE(edited(2) && !edited(3));
        EXPECT_EQ(journal.Count(), keys);
    }

    TEST_F(SceneEditHistoryTest, AMarkSetWhileNoSceneIsBoundIsOfTheScenesLoadedThen) {
        EngineEnvironment::UseSceneManager(_manager);
        _history.Clear();  // bound to no scene
        _history.MarkChangedOutside();
        EXPECT_TRUE(_history.IsDirty(*_scene));

        const IntrusivePtr<Scene> later = MakeNewScene("Later"_intern, _scene);
        ASSERT_TRUE(_manager->AddScene(later));
        EXPECT_FALSE(_history.IsDirty(*later));

        _history.Forget(*_scene);
        EXPECT_FALSE(_history.IsDirty(*_scene));
        _history.Forget(*_manager->GetSceneByName("Other"_intern));
        EXPECT_FALSE(_history.IsDirty());
        _history.Bind(*later);
        EXPECT_FALSE(_history.IsDirty());
    }

    TEST_F(SceneEditHistoryTest, AnAbortAfterAnUndoKeepsWhatAStepSetAgain) {
        TransformComponent& transform = Transform("A");
        const auto setX = [&] { transform.SetPosition2D({75.0f, transform.GetPosition2D().y}); };
        ASSERT_TRUE(EditComponent(transform, setX));

        SceneEditCapture drag;
        IComponent* const dragged[] = {&transform};
        _history.BeginEdit(*_scene, drag, dragged);
        _history.SuspendEdit(*_scene, drag);
        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        _history.RebaseEdit(*_scene, drag);
        ASSERT_TRUE(EditComponent(transform, setX));
        _history.CancelEdit(*_scene, drag);

        EXPECT_EQ(transform.GetPosition2D().x, 75.0f);
    }

}  // namespace BECore::Tests
