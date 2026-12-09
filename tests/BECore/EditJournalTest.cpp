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
            _manager = New<SceneManager>();
            _manager->Deserialize(deserializer);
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
        bool EditComponent(IComponent& component, TEdit&& edit) {
            IComponent* const components[] = {&component};
            _history.BeginEdit(*_scene, _capture, components);
            edit();
            return _history.CommitEdit(*_scene, _capture, "Edit");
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

    TEST_F(EditJournalTest, UndoAndRedoLeaveTheJournalAndForgetTakesAKeyOut) {
        ASSERT_TRUE(EditComponent(Component<RectComponent>("A"), [&] { Component<RectComponent>("A").SetSize({30.0f, 4.0f}); }));
        const EditKey key = KeyOf("A", "RectComponent", "width");

        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_TRUE(_history.GetJournal().Has(key));
        ASSERT_EQ(_history.Redo(*_scene), EditResult::Applied);
        EXPECT_TRUE(_history.GetJournal().Has(key));

        EXPECT_TRUE(_history.GetJournal().Has(key));
        EXPECT_TRUE(_history.GetJournal().Forget(key));
        EXPECT_FALSE(_history.GetJournal().Has(key));
        EXPECT_FALSE(_history.GetJournal().Forget(key));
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
