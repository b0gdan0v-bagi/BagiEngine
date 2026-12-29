// What the edit journal keeps of the edits made through a scene history, and what it leaves out (Edit/EditJournal).

#include <BECore/Edit/EditJournal.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Components/QuadRendererComponent.h>
#include <BECore/Scene/Components/RectComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/UI/UICanvasComponent.h>
#include <Common/EngineEnvironment.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kScene = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="A"><components>
      <component type="RectComponent" width="3" height="4"/>
      <component type="QuadRendererComponent"/>
    </components></node>
    <node name="B"/>
    <node name="Hud"><components><component type="UICanvasComponent"><elements><element type="UIElement" name="Panel"/></elements></component></components></node>
  </nodes></scene>
  <scene type="Scene" name="Other"><nodes><node name="Foreign"/></nodes></scene>
</scenes></SceneManager>)";

    }  // namespace

    class EditJournalTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(kScene));
            _manager = LoadTestScenes(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
            _scene = _manager->GetSceneByName("Main"_intern);
            ASSERT_NE(_scene, nullptr);
            _history.Bind(*_scene);
        }

        void TearDown() override {
            _manager.Reset();
        }

        SceneNode& Node(const char* name) {
            return Require(FindNodeBelow(_scene->GetRootNode(), name));
        }

        template <typename T>
        T& Component(const char* node) {
            return Require(Node(node).GetComponent<T>());
        }

        UICanvasComponent& Canvas() {
            return Component<UICanvasComponent>("Hud");
        }

        UIElement& Panel() {
            return Require(At(Canvas().GetRoot().children, 0));
        }

        /// The change @p edit makes to @p component, as an inspector commits it
        template <typename TEdit>
        bool EditComponent(IComponent& component, TEdit&& edit, StringView mergeTarget = {}) {
            IComponent* const components[] = {&component};
            _history.BeginEdit(*_scene, _capture, components);
            edit();
            return _history.CommitEdit(*_scene, _capture, "Edit", mergeTarget);
        }

        bool EditWidth(float width, StringView mergeTarget = {}) {
            return EditComponent(Component<RectComponent>("A"), [&] { Component<RectComponent>("A").SetSize({width, 4.0f}); }, mergeTarget);
        }

        bool EditPivot(StringView mergeTarget = {}) {
            return EditComponent(Component<RectComponent>("A"), [&] { Component<RectComponent>("A").SetPivot({0.25f, 0.5f}); }, mergeTarget);
        }

        bool Has(const EditKey& key) const {
            return _history.GetJournal().Has(key);
        }

        EditKey KeyOf(const char* node, StringView type, StringView field, uint32_t ordinal = 0) {
            return {Node(node).GetRuntimeId(), type, ordinal, {}, {}, field};
        }

        EditKey ElementKeyOf(std::initializer_list<const char*> names, StringView field) {
            EditKey key = KeyOf("Hud", "UICanvasComponent", field);
            for (const char* name : names) {
                key.elements.push_back(PoolString::Intern(name));
            }
            return key;
        }

        IntrusivePtr<SceneManager> _manager;
        Scene* _scene = nullptr;
        SceneEditHistory _history;
        SceneEditCapture _capture;
    };

    TEST_F(EditJournalTest, AFieldCommittedLikeAnInspectorDoesIsJournaledWithItsPlaceAndNothingElse) {
        ASSERT_TRUE(EditComponent(Component<QuadRendererComponent>("A"), [&] { Component<QuadRendererComponent>("A")._color = Color{1, 2, 3, 4}; }));

        const EditJournal& journal = _history.GetJournal();
        EXPECT_TRUE(journal.Has(KeyOf("A", "QuadRendererComponent", "color")));
        EXPECT_FALSE(journal.Has(KeyOf("A", "QuadRendererComponent", "blend")));
        EXPECT_FALSE(journal.Has(KeyOf("B", "QuadRendererComponent", "color")));
        EXPECT_FALSE(journal.Has(KeyOf("A", "QuadRendererComponent", "color", 1))) << "the second quad of the node is another place";
        EXPECT_EQ(journal.Count(), 1u);
    }

    TEST_F(EditJournalTest, AWriteWithNoCommitIsNotJournal) {
        // What a component does in code: the scene changes, and no step is made
        Component<QuadRendererComponent>("A")._color = Color{9, 9, 9, 9};
        Component<RectComponent>("A").SetSize({30.0f, 4.0f});
        Panel().interactive = true;

        EXPECT_EQ(_history.GetJournal().Count(), 0u);
    }

    TEST_F(EditJournalTest, AnEditThatChangesNothingIsNotJournal) {
        EXPECT_FALSE(EditComponent(Component<RectComponent>("A"), [] {}));
        EXPECT_FALSE(_history.SetNodeLayer(*_scene, Node("A"), Node("A").GetLayer()));

        EXPECT_EQ(_history.GetJournal().Count(), 0u);
    }

    TEST_F(EditJournalTest, ALayerEditIsJournaledAsAFieldOfTheNode) {
        ASSERT_TRUE(_history.SetNodeLayer(*_scene, Node("B"), 7));

        EXPECT_TRUE(_history.GetJournal().Has({Node("B").GetRuntimeId(), {}, 0, {}, {}, "layer"}));
        EXPECT_FALSE(_history.GetJournal().Has({Node("A").GetRuntimeId(), {}, 0, {}, {}, "layer"}));
    }

    TEST_F(EditJournalTest, AControlStyleWriteOfOneFieldIsJournaled) {
        RectComponent& rect = Component<RectComponent>("A");
        IComponent* const edited[] = {&rect};
        _history.BeginEdit(*_scene, _capture, edited);
        ASSERT_TRUE(SetProperty(TypedRef::Of(rect), "width", PropertyValue(std::in_place_type<double>, 12.0)).has_value());
        rect.OnPropertyWritten("width");
        ASSERT_TRUE(_history.CommitEdit(*_scene, _capture, "Set width of RectComponent"));

        EXPECT_TRUE(_history.GetJournal().Has(KeyOf("A", "RectComponent", "width")));
        EXPECT_EQ(_history.GetJournal().Count(), 1u);
    }

    TEST_F(EditJournalTest, EveryEditOfAGroupIsJournaled) {
        _history.BeginGroup(*_scene, "Several");
        ASSERT_TRUE(EditComponent(Component<QuadRendererComponent>("A"), [&] { Component<QuadRendererComponent>("A")._color = Color{1, 1, 1, 1}; }));
        ASSERT_TRUE(EditComponent(Component<RectComponent>("A"), [&] { Component<RectComponent>("A").SetPivot({0.25f, 0.5f}); }));
        ASSERT_TRUE(_history.SetNodeLayer(*_scene, Node("A"), 2));
        ASSERT_TRUE(_history.EndGroup());

        const EditJournal& journal = _history.GetJournal();
        EXPECT_TRUE(journal.Has(KeyOf("A", "QuadRendererComponent", "color")));
        EXPECT_TRUE(journal.Has(KeyOf("A", "RectComponent", "pivotX")));
        EXPECT_TRUE(journal.Has({Node("A").GetRuntimeId(), {}, 0, {}, {}, "layer"}));
    }

    TEST_F(EditJournalTest, AFieldOfACanvasElementIsKeyedByTheNamesDownToTheElement) {
        Panel().AddChild("Inner"_intern);
        ASSERT_TRUE(EditComponent(Canvas(), [&] {
            Panel().interactive = true;
            Panel().children.front()->blocksInput = true;
        }));

        const EditJournal& journal = _history.GetJournal();
        EXPECT_TRUE(journal.Has(ElementKeyOf({"Panel"}, "interactive")));
        EXPECT_TRUE(journal.Has(ElementKeyOf({"Panel", "Inner"}, "blocksInput")));
        EXPECT_FALSE(journal.Has(ElementKeyOf({"Inner"}, "blocksInput")));
        EXPECT_FALSE(journal.Has(ElementKeyOf({}, "interactive")));
    }

    TEST_F(EditJournalTest, ARenamedElementKeepsTheKeysOfItsOldNameAndNewEditsGoUnderTheNew) {
        ASSERT_TRUE(EditComponent(Canvas(), [&] { Panel().interactive = true; }));
        ASSERT_TRUE(EditComponent(Canvas(), [&] { Panel().name = "Renamed"_intern; }));
        ASSERT_TRUE(EditComponent(Canvas(), [&] { Panel().blocksInput = true; }));

        const EditJournal& journal = _history.GetJournal();
        // To a node file an element of another name is another element, so the old key is a field of one that is no longer there
        EXPECT_TRUE(journal.Has(ElementKeyOf({"Panel"}, "interactive")));
        EXPECT_FALSE(journal.Has(ElementKeyOf({"Renamed"}, "interactive")));
        EXPECT_TRUE(journal.Has(ElementKeyOf({"Renamed"}, "name")));
        EXPECT_TRUE(journal.Has(ElementKeyOf({"Renamed"}, "blocksInput")));
    }

    TEST_F(EditJournalTest, UndoTakesTheKeysOfTheStepOutAndRedoPutsThemBack) {
        ASSERT_TRUE(EditWidth(30.0f));
        const EditKey key = KeyOf("A", "RectComponent", "width");

        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_FALSE(Has(key)) << "the field is the base's again: nothing may apply it";
        ASSERT_EQ(_history.Redo(*_scene), EditResult::Applied);
        EXPECT_TRUE(Has(key));
        EXPECT_EQ(_history.GetJournal().Count(), 1u);
    }

    TEST_F(EditJournalTest, AKeyAnEarlierStepAddedStaysWhenALaterEditOfTheFieldIsUndone) {
        ASSERT_TRUE(EditWidth(30.0f));
        ASSERT_TRUE(EditWidth(40.0f));
        const EditKey key = KeyOf("A", "RectComponent", "width");

        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_TRUE(Has(key)) << "the first edit is still there";
        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_FALSE(Has(key));
        ASSERT_EQ(_history.Redo(*_scene), EditResult::Applied);
        EXPECT_TRUE(Has(key));
        ASSERT_EQ(_history.Redo(*_scene), EditResult::Applied);
        EXPECT_TRUE(Has(key));
    }

    TEST_F(EditJournalTest, ANewEditAfterAnUndoForgetsTheStepItReplacesAndKeepsItsOwnKeys) {
        ASSERT_TRUE(EditWidth(30.0f));
        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        ASSERT_TRUE(EditPivot());

        EXPECT_FALSE(Has(KeyOf("A", "RectComponent", "width")));
        EXPECT_TRUE(Has(KeyOf("A", "RectComponent", "pivotX")));
        EXPECT_EQ(_history.Redo(*_scene), EditResult::NothingToDo);
    }

    TEST_F(EditJournalTest, AMergedGestureIsOneStepWhoseUndoTakesEveryKeyOfItOut) {
        ASSERT_TRUE(EditWidth(30.0f, "drag"));
        ASSERT_TRUE(EditPivot("drag"));
        ASSERT_TRUE(_history.SetNodeLayer(*_scene, Node("A"), 4, "drag"));
        ASSERT_EQ(_history.GetSteps().GetStepCount(), 1u);
        const EditKey layer{Node("A").GetRuntimeId(), {}, 0, {}, {}, "layer"};

        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(_history.GetJournal().Count(), 0u);
        ASSERT_EQ(_history.Redo(*_scene), EditResult::Applied);
        EXPECT_TRUE(Has(KeyOf("A", "RectComponent", "width")));
        EXPECT_TRUE(Has(KeyOf("A", "RectComponent", "pivotX")));
        EXPECT_TRUE(Has(layer));
    }

    TEST_F(EditJournalTest, AGestureThatEndsWhereItBeganLeavesNoStepAndNoKey) {
        ASSERT_TRUE(EditWidth(30.0f, "drag"));
        ASSERT_TRUE(EditWidth(3.0f, "drag"));

        EXPECT_EQ(_history.GetSteps().GetStepCount(), 0u);
        EXPECT_EQ(_history.GetJournal().Count(), 0u) << "no step is left whose undo would take the key out";

        const int32_t layer = Node("A").GetLayer();
        ASSERT_TRUE(_history.SetNodeLayer(*_scene, Node("A"), layer + 4, "drag"));
        ASSERT_TRUE(_history.SetNodeLayer(*_scene, Node("A"), layer, "drag"));

        EXPECT_EQ(_history.GetSteps().GetStepCount(), 0u);
        EXPECT_EQ(_history.GetJournal().Count(), 0u);
    }

    TEST_F(EditJournalTest, AKeyAnEarlierStepAddedStaysWhenALaterGestureEndsWhereItBegan) {
        ASSERT_TRUE(EditWidth(30.0f));
        ASSERT_TRUE(EditWidth(40.0f, "drag"));
        ASSERT_TRUE(EditWidth(30.0f, "drag"));

        ASSERT_EQ(_history.GetSteps().GetStepCount(), 1u);
        EXPECT_TRUE(Has(KeyOf("A", "RectComponent", "width")));
    }

    TEST_F(EditJournalTest, AGroupUndoesAsOneAndTheJournalCommandsAreNoEditsOfIt) {
        _history.BeginGroup(*_scene, "Several");
        ASSERT_TRUE(EditWidth(30.0f));
        ASSERT_TRUE(_history.SetNodeLayer(*_scene, Node("A"), 2));
        ASSERT_NE(_history.GetOpenGroup(), nullptr);
        EXPECT_EQ(_history.GetOpenGroup()->GetEditCount(), 2u);
        ASSERT_TRUE(_history.EndGroup());
        ASSERT_EQ(_history.GetSteps().GetStepCount(), 1u);

        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(_history.GetJournal().Count(), 0u);
        ASSERT_EQ(_history.Redo(*_scene), EditResult::Applied);
        EXPECT_EQ(_history.GetJournal().Count(), 2u);
    }

    TEST_F(EditJournalTest, ARolledBackGroupTakesItsKeysOutToo) {
        _history.BeginGroup(*_scene, "Several");
        ASSERT_TRUE(EditWidth(30.0f));
        ASSERT_TRUE(_history.SetNodeLayer(*_scene, Node("A"), 2));

        ASSERT_EQ(_history.RollbackGroup(*_scene), EditResult::Applied);

        EXPECT_EQ(_history.GetJournal().Count(), 0u);
    }

    TEST_F(EditJournalTest, AStepTheHistoryDroppedAtItsCapLeavesTheJournalAsItIs) {
        ASSERT_TRUE(_history.SetNodeLayer(*_scene, Node("A"), 1));
        for (size_t i = 0; i < CommandHistory::kMaxSteps; ++i) {
            ASSERT_TRUE(_history.SetNodeLayer(*_scene, Node("B"), static_cast<int32_t>(i) + 1));
        }
        ASSERT_EQ(_history.GetSteps().GetStepCount(), CommandHistory::kMaxSteps) << "the oldest step, the layer of A, is gone";

        EXPECT_TRUE(Has({Node("A").GetRuntimeId(), {}, 0, {}, {}, "layer"})) << "nothing leads back to it, so nothing takes its key out";
        EXPECT_TRUE(Has({Node("B").GetRuntimeId(), {}, 0, {}, {}, "layer"}));
    }

    TEST_F(EditJournalTest, EachRemovedChildOfOneNameIsARecordOfItsOwn) {
        const uint64_t parent = Node("B").GetRuntimeId();
        const IntrusivePtr<SceneNode> first = _history.AddNode(*_scene, "Twin"_intern, &Node("B"));
        const IntrusivePtr<SceneNode> second = _history.AddNode(*_scene, "Twin"_intern, &Node("B"));
        const EditKey record = EditKey::OfChildRemoved(parent, "Twin"_intern);
        ASSERT_TRUE(_history.RemoveNode(*_scene, Require(first)));
        ASSERT_TRUE(_history.RemoveNode(*_scene, Require(second)));
        EXPECT_EQ(_history.GetJournal().CountRemovals(record), 2u);

        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(_history.GetJournal().CountRemovals(record), 1u) << "the first removal is still there";
        ASSERT_EQ(_history.Redo(*_scene), EditResult::Applied);
        _history.ForgetEdit(record);

        EXPECT_EQ(_history.GetJournal().CountRemovals(record), 1u) << "a revert takes back one of them";
    }

    TEST_F(EditJournalTest, ForgetTakesAKeyOutAndTheStepOfAnEditStillPutsItBackAtRedo) {
        ASSERT_TRUE(EditWidth(30.0f));
        const EditKey key = KeyOf("A", "RectComponent", "width");

        EXPECT_TRUE(_history.GetJournal().Forget(key));
        EXPECT_FALSE(Has(key));
        EXPECT_FALSE(_history.GetJournal().Forget(key));
        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        ASSERT_EQ(_history.Redo(*_scene), EditResult::Applied);
        EXPECT_TRUE(Has(key));
    }

    TEST_F(EditJournalTest, DroppingTheStepsKeepsTheJournalAndBindingToAnotherSceneClearsIt) {
        ASSERT_TRUE(EditComponent(Component<RectComponent>("A"), [&] { Component<RectComponent>("A").SetSize({30.0f, 4.0f}); }));
        const EditKey key = KeyOf("A", "RectComponent", "width");

        _history.DropSteps();
        EXPECT_TRUE(_history.GetJournal().Has(key)) << "a node file swap drops the steps and keeps the runtime ids of the nodes it pairs";

        _history.Bind(Require(_manager->GetSceneByName("Other"_intern)));
        EXPECT_FALSE(_history.GetJournal().Has(key));
        EXPECT_EQ(_history.GetJournal().Count(), 0u);
    }

    TEST_F(EditJournalTest, ATrialHasAJournalOfItsOwnAndGivesTheOldOneBack) {
        ASSERT_TRUE(EditComponent(Component<RectComponent>("A"), [&] { Component<RectComponent>("A").SetSize({30.0f, 4.0f}); }));

        _history.OpenTrial();
        EXPECT_EQ(_history.GetJournal().Count(), 0u);
        ASSERT_TRUE(EditComponent(Component<RectComponent>("A"), [&] { Component<RectComponent>("A").SetPivot({0.25f, 0.5f}); }));
        EXPECT_TRUE(_history.GetJournal().Has(KeyOf("A", "RectComponent", "pivotX")));
        _history.DropTrial();

        EXPECT_TRUE(_history.GetJournal().Has(KeyOf("A", "RectComponent", "width")));
        EXPECT_FALSE(_history.GetJournal().Has(KeyOf("A", "RectComponent", "pivotX")));
    }

}  // namespace BECore::Tests
