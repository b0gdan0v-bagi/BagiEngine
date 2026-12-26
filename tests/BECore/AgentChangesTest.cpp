// The list of what agents changed in a scene and the person has not decided on (Widgets/Feedback/AgentChanges), over an edit history of its own.

#include <BECore/Control/ControlService.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Widgets/Feedback/AgentChanges.h>
#include <Widgets/Feedback/TouchHighlights.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kScenes = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Board"><components><component type="TransformComponent" x="1"/></components></node>
    <node name="Cell"/>
  </nodes></scene>
  <scene type="Scene" name="Other"><nodes/></scene>
</scenes></SceneManager>)";

        class AgentChangesTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                XmlDeserializer deserializer;
                ASSERT_TRUE(deserializer.LoadFromString(kScenes));
                _manager = New<SceneManager>();
                _manager->Deserialize(deserializer);
                _manager->Initialize();
                _scene = _manager->GetSceneByName("Main"_intern);
                ASSERT_NE(_scene, nullptr);
                _active = _scene;
                _history.Bind(*_scene);
                _history.SetAuthorSource([this] { return _author; });
                _changes.Connect(_history, [this] { return _active; });
            }

            void TearDown() override {
                _changes.Reset();
                _manager.Reset();
            }

            SceneNode& Node(const char* name) {
                return Require(FindNodeBelow(_scene->GetRootNode(), name));
            }

            /// One step that sets the layer of @p node, made by @p author
            void Layer(StringView author, const char* node, int32_t layer) {
                _author = String(author);
                ASSERT_TRUE(_history.SetNodeLayer(*_scene, Node(node), layer));
            }

            /// One step that writes the x of the transform of `Board`, made by @p author
            void MoveBoard(StringView author, float x) {
                _author = String(author);
                TransformComponent& transform = Require(Node("Board").GetComponent<TransformComponent>());
                IComponent* const components[] = {&transform};
                SceneEditCapture capture;
                _history.BeginEdit(*_scene, capture, components);
                Vec3 position = transform.GetPosition();
                position.x = x;
                transform.SetPosition(position);
                ASSERT_TRUE(_history.CommitEdit(*_scene, capture, "Move"));
            }

            Span<const AgentChangeGroup> Groups() {
                _changes.Update();
                return _changes.GetGroups();
            }

            const AgentChangeGroup& Group(size_t index) {
                const Span<const AgentChangeGroup> groups = Groups();
                EXPECT_LT(index, groups.size());
                return groups[index];
            }

            ControlService _service;
            IntrusivePtr<SceneManager> _manager;
            Scene* _scene = nullptr;
            Scene* _active = nullptr;
            SceneEditHistory _history;
            AgentChanges _changes;
            String _author;
        };

        AgentChangeRow MakeRow(uint64_t node, StringView component, const String& field) {
            AgentChangeRow row;
            row.node = node;
            row.component = component;
            row.field = field;
            return row;
        }

        Vector<AgentChangeLine> Collapse(const Vector<AgentChangeRow>& rows) {
            Vector<AgentChangeLine> lines;
            CollapseAgentChanges({rows.data(), rows.size()}, lines);
            return lines;
        }

    }  // namespace

    TEST_F(AgentChangesTest, RunsOfOneAgentAreCardsNewestFirstAndAPersonsStepSplitsThem) {
        Layer("tool", "Board", 1);
        Layer("tool", "Cell", 1);
        Layer("editor", "Board", 2);
        Layer("tool", "Board", 3);
        Layer("other", "Cell", 2);
        Layer("console", "Cell", 3);

        const Span<const AgentChangeGroup> groups = Groups();
        ASSERT_EQ(groups.size(), 3u);
        EXPECT_EQ(groups[0].author, "other");
        EXPECT_EQ(groups[1].author, "tool");
        EXPECT_EQ(groups[1].rows.size(), 1u);
        EXPECT_EQ(groups[2].author, "tool");
        EXPECT_EQ(groups[2].rows.size(), 2u);
    }

    TEST_F(AgentChangesTest, TheWritesOfOneFieldInARunAreOneRowAndAFieldWrittenBackIsNone) {
        _author = "tool";
        _history.BeginGroup(*_scene, "Tune");
        MoveBoard("tool", 5.0f);
        Layer("tool", "Cell", 4);
        MoveBoard("tool", 9.0f);
        Layer("tool", "Cell", 0);
        ASSERT_TRUE(_history.EndGroup());

        ASSERT_EQ(Groups().size(), 1u);
        const AgentChangeGroup& group = Group(0);
        ASSERT_EQ(group.rows.size(), 1u);
        const AgentChangeRow& row = group.rows.front();
        EXPECT_EQ(row.node, Node("Board").GetRuntimeId());
        EXPECT_EQ(row.nodePath, "Board");
        EXPECT_EQ(row.component, "TransformComponent");
        EXPECT_NE(row.before.find('1'), String::npos) << row.before.c_str();
        EXPECT_NE(row.after.find('9'), String::npos) << row.after.c_str();
        EXPECT_EQ(row.label, "Tune");
        EXPECT_EQ(row.after.find('5'), String::npos) << "the value in between is not shown";
    }

    TEST_F(AgentChangesTest, ANodeThatCameAndWentIsNoRowAndARemovedOneKeepsItsName) {
        _author = "tool";
        _history.BeginGroup(*_scene, "Tree");
        const IntrusivePtr<SceneNode> added = _history.AddNode(*_scene, "Temporary"_intern);
        ASSERT_TRUE(added);
        ASSERT_TRUE(_history.SetNodeLayer(*_scene, *added, 2));
        ASSERT_TRUE(_history.RemoveNode(*_scene, *added));
        ASSERT_TRUE(_history.RemoveNode(*_scene, Node("Cell")));
        ASSERT_TRUE(_history.EndGroup());

        const AgentChangeGroup& group = Group(0);
        ASSERT_EQ(group.rows.size(), 1u);
        EXPECT_EQ(group.rows.front().action, EditAction::Remove);
        EXPECT_EQ(group.rows.front().nodePath, "Cell");
    }

    TEST_F(AgentChangesTest, OnlyTheTopRunIsRevertedAndTheOneBelowFollows) {
        Layer("tool", "Board", 1);
        Layer("editor", "Board", 2);
        Layer("tool", "Cell", 3);
        ASSERT_EQ(Groups().size(), 2u);
        EXPECT_EQ(Group(0).block, AgentRevertBlock::None);
        EXPECT_EQ(Group(1).block, AgentRevertBlock::NewerStep);
        EXPECT_EQ(_changes.Revert(Group(1).id), AgentSettleResult::Blocked);
        EXPECT_EQ(Node("Board").GetLayer(), 2);

        EXPECT_EQ(_changes.Revert(Group(0).id), AgentSettleResult::Done);
        EXPECT_EQ(Node("Cell").GetLayer(), 0);
        EXPECT_EQ(Node("Board").GetLayer(), 2) << "the person's step stays";
        ASSERT_EQ(Groups().size(), 1u) << "what is taken back is pending no more";

        ASSERT_EQ(_history.Redo(*_scene), EditResult::Applied);
        EXPECT_EQ(Groups().size(), 2u) << "a redo brings the card back";
    }

    TEST_F(AgentChangesTest, ACardThatGrewSinceItWasReadIsNotSettled) {
        Layer("tool", "Board", 1);
        const AgentChangeId read = Group(0).id;
        Layer("tool", "Board", 2);

        EXPECT_EQ(_changes.Revert(read), AgentSettleResult::Stale);
        EXPECT_FALSE(_changes.Keep(read));
        EXPECT_EQ(Node("Board").GetLayer(), 2);
        ASSERT_EQ(Groups().size(), 1u);
        EXPECT_NE(Group(0).id, read);
    }

    TEST_F(AgentChangesTest, KeptStepsLeaveTheListAndTheirFieldsLoseTheMarks) {
        TouchHighlights& highlights = TouchHighlights::GetInstance();
        highlights.Connect(_service.Touches());
        const IntrusivePtr<ControlClient> agent = _service.OpenLocalClient("tool");
        Layer("tool", "Cell", 1);
        Layer("editor", "Cell", 2);
        MoveBoard("tool", 7.0f);
        const uint64_t board = Node("Board").GetRuntimeId();
        const String moved = Group(0).rows.front().field;
        _service.ReportTouch(agent.Get(), board, "TransformComponent", moved);
        highlights.Update(0.0f);
        ASSERT_NE(highlights.FindMark(board, "TransformComponent", moved), nullptr);

        EXPECT_TRUE(_changes.Keep(Group(0).id));

        EXPECT_EQ(highlights.FindMark(board, "TransformComponent", moved), nullptr);
        EXPECT_TRUE(_history.GetSteps().GetStep(2).kept);
        ASSERT_EQ(Groups().size(), 1u);
        EXPECT_EQ(Group(0).block, AgentRevertBlock::NewerStep) << "what is kept is never taken back by a card below it";
        highlights.Reset();
    }

    TEST_F(AgentChangesTest, ACardWarnsOfAPersonsEditInsideAndOfASave) {
        _author = "tool";
        _history.BeginGroup(*_scene, "Mixed");
        Layer("tool", "Board", 1);
        Layer("editor", "Cell", 1);
        ASSERT_TRUE(_history.EndGroup());
        EXPECT_TRUE(Group(0).mixed);
        EXPECT_FALSE(Group(0).saved);

        _history.MarkSaved();
        EXPECT_TRUE(Group(0).saved);

        Layer("editor", "Board", 2);
        _history.MarkSaved();
        _author = "tool";
        _history.BeginGroup(*_scene, "Saved while open");
        Layer("tool", "Board", 3);
        _history.MarkSaved();
        ASSERT_TRUE(_history.EndGroup());
        EXPECT_TRUE(Group(0).saved) << "the file holds it, whatever the saved position says";
        EXPECT_FALSE(Group(0).mixed);
    }

    TEST_F(AgentChangesTest, AnOpenGroupAndAnotherSceneBlockTheRevert) {
        Layer("tool", "Board", 1);
        ASSERT_EQ(Group(0).block, AgentRevertBlock::None);

        _author = "tool";
        _history.BeginGroup(*_scene, "Open");
        EXPECT_EQ(Group(0).block, AgentRevertBlock::OpenGroup);
        EXPECT_FALSE(_history.EndGroup());
        EXPECT_EQ(Group(0).block, AgentRevertBlock::None);

        _active = _manager->GetSceneByName("Other"_intern);
        EXPECT_EQ(Group(0).block, AgentRevertBlock::OtherScene);
        EXPECT_EQ(_changes.Revert(Group(0).id), AgentSettleResult::Blocked);
        EXPECT_TRUE(Group(0).rows.front().nodePath.empty());
    }

    // A Play opens a trial of the history (Edit/CLAUDE.md, "Play session"): the steps of before are set aside and those of the Play are thrown away at Stop
    TEST_F(AgentChangesTest, DuringAPlayTheListHoldsTheStepsOfThePlayWithNoRevert) {
        Layer("tool", "Board", 1);
        const AgentChangeId before = Group(0).id;

        _history.OpenTrial();
        EXPECT_TRUE(Groups().empty());
        Layer("tool", "Board", 2);
        ASSERT_EQ(Groups().size(), 1u);
        EXPECT_NE(Group(0).id, before);
        EXPECT_EQ(Group(0).block, AgentRevertBlock::Play);
        EXPECT_EQ(_changes.Revert(Group(0).id), AgentSettleResult::Blocked);

        _history.DropTrial();
        ASSERT_EQ(Groups().size(), 1u);
        EXPECT_EQ(Group(0).id, before);
        EXPECT_EQ(Group(0).block, AgentRevertBlock::None);
    }

    TEST_F(AgentChangesTest, ManyNodesMakeOneLine) {
        constexpr size_t kNodes = 100;
        _author = "editor";
        Vector<IntrusivePtr<SceneNode>> nodes;
        for (size_t i = 0; i < kNodes; ++i) {
            nodes.push_back(_history.AddNode(*_scene, "Piece"_intern));
        }
        _author = "tool";
        _history.BeginGroup(*_scene, "All");
        for (const IntrusivePtr<SceneNode>& node : nodes) {
            ASSERT_TRUE(_history.SetNodeLayer(*_scene, *node, 5));
        }
        ASSERT_TRUE(_history.EndGroup());

        const AgentChangeGroup& group = Group(0);
        EXPECT_EQ(group.rows.size(), kNodes);
        ASSERT_EQ(group.lines.size(), 1u);
        EXPECT_EQ(group.lines.front().kind, AgentChangeLineKind::Field);
        EXPECT_EQ(group.lines.front().nodes, kNodes);
    }

    TEST(AgentChangeLinesTest, ManyFieldsOfFewNodesAreALinePerNodeAndWhatDoesNotFitIsCounted) {
        Vector<AgentChangeRow> rows;
        for (size_t field = 0; field < 12; ++field) {
            rows.push_back(MakeRow(1, "TextComponent", Format("field{}", field)));
        }
        rows.push_back(MakeRow(2, "TextComponent", "field0"));
        const Vector<AgentChangeLine> byNode = Collapse(rows);
        ASSERT_EQ(byNode.size(), 2u);
        EXPECT_EQ(byNode[0].kind, AgentChangeLineKind::Node);
        EXPECT_EQ(byNode[0].rows, 12u);
        EXPECT_EQ(byNode[1].kind, AgentChangeLineKind::Row);

        rows.clear();
        for (size_t i = 0; i < 20; ++i) {
            rows.push_back(MakeRow(i + 1, "TextComponent", Format("field{}", i)));
        }
        const Vector<AgentChangeLine> cut = Collapse(rows);
        ASSERT_EQ(cut.size(), kMaxAgentChangeLines);
        EXPECT_EQ(cut.back().kind, AgentChangeLineKind::More);
        EXPECT_EQ(cut.back().rows, 20u - (kMaxAgentChangeLines - 1));
    }

    TEST_F(AgentChangesTest, AnUpdateWithNothingMovedReadsNothing) {
        Layer("tool", "Board", 1);
        _changes.Update();
        const uint64_t revision = _changes.GetRevision();

        _changes.Update();
        EXPECT_EQ(_changes.GetRevision(), revision);
        ExpectNoAllocations([this] { _changes.Update(); });
    }

}  // namespace BECore::Tests
