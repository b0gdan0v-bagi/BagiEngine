// The list of what agents changed and the person has not decided on (Widgets/Feedback/AgentChanges), over histories and documents of its own.

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/Material/MaterialDocumentSource.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <BECore/Widgets/DocumentControl.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <Common/AllocCheck.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Fuzz/FuzzProbeAccess.h>
#include <Fuzz/MemoryDocuments.h>
#include <LuauHost/ScriptComponent.h>
#include <Widgets/EditorLayout/EditorPanelIds.h>
#include <Widgets/EditorLayout/PanelShell/PanelRail.h>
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
    <node name="Hud"><components><component type="UICanvasComponent"><elements>
      <element type="UIElement" name="First"/><element type="UIElement" name="Second"/>
    </elements></component></components></node>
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
                _manager = LoadTestScenes(deserializer);
                _manager->Initialize();
                _scene = _manager->GetSceneByName("Main"_intern);
                ASSERT_NE(_scene, nullptr);
                _active = _scene;
                _history.Bind(*_scene);
                _history.SetAuthorSource([this] { return _author; });
                _changes.Connect({&_history, [this] { return _active; }, &_documents, &_service.FileTouches()});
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

            UICanvasComponent& Canvas() {
                return Require(Node("Hud").GetComponent<UICanvasComponent>());
            }

            /// One step of `tool` that renames the element of the canvas of `Hud` that the path of @p places leads to
            void RenameElement(std::initializer_list<size_t> places, const char* name) {
                _author = "tool";
                UIElement* element = &Canvas().GetRoot();
                for (const size_t place : places) {
                    element = At(element->children, place).Get();
                }
                IComponent* const components[] = {&Canvas()};
                SceneEditCapture capture;
                _history.BeginEdit(*_scene, capture, components);
                element->name = PoolString::Intern(StringView(name));
                ASSERT_TRUE(_history.CommitEdit(*_scene, capture, "Rename"));
            }

            /// The rows of the writes of the top card, as `path: before -> after`
            Vector<String> Writes() {
                Vector<String> writes;
                for (const AgentChangeRow& row : Group(0).rows) {
                    if (row.action == EditAction::Write) {
                        writes.push_back("{}: {} -> {}"_format(row.field.c_str(), row.before.c_str(), row.after.c_str()));
                    }
                }
                return writes;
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

            /// The open document `config:App` over _state, reached by the `doc_*` methods as the client `tool`
            Fuzz::MemoryDocument& AddDocument() {
                RegisterDocumentControl(_service, _documents, _panels, [] { return true; });
                _configHandle = _documents.Add(_configs);
                Fuzz::MemoryDocument& document = _configs.Add("App", Fuzz::MakeProbeRef(_state));
                document.opened = true;
                return document;
            }

            /// One call of the client `tool`, which has to be taken
            void Client(StringView method, StringView params) {
                ControlReply reply;
                _service.Post(MakeRequestText(1, method, params), [&reply](const String& text) { reply = ControlReply(StringView(text)); }, _tool);
                _service.Drain();
                EXPECT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
            }

            /// A change of the file @p path that the client `tool` reports
            void Touch(const char* path, ControlFileChange change) {
                _service.RegisterHandler("touch", [this, path, change](ControlCall& call) {
                    _service.ReportFileTouch(path, change);
                    call.ReplyEmpty();
                });
                Client("touch", "{}");
            }

            ControlService _service;
            IntrusivePtr<ControlClient> _tool = _service.OpenLocalClient("tool");
            Fuzz::ProbeState _state = Fuzz::MakeFilledProbe();
            Fuzz::MemoryDocumentSource _configs{EditorDocumentKind::Config};
            // After the sources: a handle ends before its source
            ContentDocuments _documents;
            ContentDocumentsHandle _configHandle;
            EditorDocuments _panels;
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
        EXPECT_EQ(row.before, "1") << "a person reads the value, not its file form";
        EXPECT_EQ(row.after, "9");
        EXPECT_EQ(row.label, "Tune");
        EXPECT_EQ(row.after.find('5'), String::npos) << "the value in between is not shown";
    }

    TEST_F(AgentChangesTest, AValueOfSeveralPartsReadsAsItsNamedParts) {
        _author = "tool";
        TransformComponent& transform = Require(Node("Board").GetComponent<TransformComponent>());
        IComponent* const components[] = {&transform};
        SceneEditCapture capture;
        _history.BeginEdit(*_scene, capture, components);
        transform.SetRotation(Quat::FromEuler({0.0f, 0.0f, 1.0f}));
        ASSERT_TRUE(_history.CommitEdit(*_scene, capture, "Turn"));

        ASSERT_EQ(Groups().size(), 1u);
        ASSERT_EQ(Group(0).rows.size(), 1u);
        const String& after = Group(0).rows.front().after;
        EXPECT_NE(after.find("w="), String::npos) << after.c_str();
        EXPECT_EQ(after.find('<'), String::npos) << after.c_str();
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

    TEST_F(AgentChangesTest, WhatWasBelowARemovedNodeAndCameInTheRunIsNoRow) {
        _author = "editor";
        ASSERT_TRUE(_history.AddNode(*_scene, "Old"_intern, &Node("Board")));
        _author = "tool";
        _history.BeginGroup(*_scene, "Tree");
        const IntrusivePtr<SceneNode> parent = _history.AddNode(*_scene, "Temporary"_intern);
        ASSERT_TRUE(parent);
        const IntrusivePtr<SceneNode> child = _history.AddNode(*_scene, "Child"_intern, parent.Get());
        ASSERT_TRUE(child);
        ASSERT_TRUE(_history.SetNodeLayer(*_scene, *child, 2));
        ASSERT_TRUE(_history.RemoveNode(*_scene, *parent));
        // Of a copy, what is below it came with it and has no row of its own
        const IntrusivePtr<SceneNode> copy = _history.DuplicateNode(*_scene, Node("Board"));
        ASSERT_TRUE(copy);
        ASSERT_TRUE(_history.SetNodeLayer(*_scene, Require(FindNodeBelow(*copy, "Old")), 3));
        ASSERT_TRUE(_history.RemoveNode(*_scene, *copy));
        // Of a node that was there before, what was below it is gone with it
        ASSERT_TRUE(_history.SetNodeLayer(*_scene, Require(FindNodeBelow(Node("Board"), "Old")), 4));
        ASSERT_TRUE(_history.RemoveNode(*_scene, Node("Board")));
        ASSERT_TRUE(_history.EndGroup());

        const AgentChangeGroup& group = Group(0);
        ASSERT_EQ(group.rows.size(), 1u);
        EXPECT_EQ(group.rows.front().action, EditAction::Remove);
        EXPECT_EQ(group.rows.front().nodePath, "Board");
    }

    TEST_F(AgentChangesTest, ARowFollowsItsScriptWhenAnotherIsRemovedOrMoved) {
        const auto addScript = [this](const char* name) {
            pugi::xml_document document;
            const String text = Format(R"(<component type="ScriptComponent" script="{}"/>)", name);
            ASSERT_TRUE(document.load_string(text.c_str()));
            ASSERT_TRUE(_history.AddComponent(*_scene, Node("Cell"), DeserializeComponent(document.document_element(), "test")));
        };
        const auto script = [this](size_t place) -> ScriptComponent& { return static_cast<ScriptComponent&>(Require(At(Node("Cell").GetComponents(), place))); };
        const auto write = [this, &script](size_t place, const char* value) {
            IComponent* const components[] = {&script(place)};
            SceneEditCapture capture;
            _history.BeginEdit(*_scene, capture, components);
            script(place)._script = value;
            ASSERT_TRUE(_history.CommitEdit(*_scene, capture, "Write"));
        };
        _author = "editor";
        addScript("first");
        addScript("second");
        addScript("third");

        _author = "tool";
        _history.BeginGroup(*_scene, "Scripts");
        write(2, "third, once");
        write(1, "second, once");
        ASSERT_TRUE(_history.RemoveComponent(*_scene, Node("Cell"), script(0)));
        write(1, "third, twice");
        ASSERT_TRUE(_history.MoveComponent(*_scene, Node("Cell"), script(1), 0));
        write(0, "third, at last");
        write(1, "second, at last");
        ASSERT_TRUE(_history.EndGroup());

        Vector<String> writes;
        for (const AgentChangeRow& row : Group(0).rows) {
            if (row.action == EditAction::Write) {
                writes.push_back("{}: {} -> {}"_format(row.componentIndex, row.before.c_str(), row.after.c_str()));
            }
        }
        EXPECT_EQ(writes, (Vector<String>{"0: third -> third, at last", "1: second -> second, at last"}));
    }

    TEST_F(AgentChangesTest, AWriteAfterAListGrewOrShrankIsARowOfItsOwn) {
        RenameElement({0}, "Renamed");
        _author = "tool";
        ASSERT_TRUE(_history.InsertListElement(*_scene, Canvas(), "elements", size_t{0}, "UIElement").has_value());
        RenameElement({0}, "Made");
        ASSERT_TRUE(_history.RemoveListElement(*_scene, Canvas(), "elements", 0).has_value());
        // Back to what the first write found, at the same path: joined, it would erase that write
        RenameElement({0}, "First");

        EXPECT_EQ(Writes(), (Vector<String>{"elements[0].name: First -> Renamed", R"(elements[0].name: "" -> Made)", "elements[0].name: Renamed -> First"}));
    }

    TEST_F(AgentChangesTest, AListEditKeepsApartOnlyTheWritesBelowThatList) {
        _author = "tool";
        ASSERT_TRUE(_history.InsertListElement(*_scene, Canvas(), "elements[0].children", {}, "UIElement").has_value());
        ASSERT_TRUE(_history.InsertListElement(*_scene, Canvas(), "elements[0].children", {}, "UIElement").has_value());
        RenameElement({0}, "Top1");
        RenameElement({0, 0}, "Child1");
        MoveBoard("tool", 5.0f);
        _author = "tool";
        ASSERT_TRUE(_history.RemoveListElement(*_scene, Canvas(), "elements[0].children", 0).has_value());
        RenameElement({0}, "Top2");
        RenameElement({0, 0}, "Child2");
        MoveBoard("tool", 9.0f);

        const Vector<String> writes = Writes();
        ASSERT_EQ(writes.size(), 4u);
        EXPECT_EQ(writes[0], "elements[0].name: First -> Top2") << "a field above the list joins as before";
        EXPECT_EQ(writes[1], R"(elements[0].children[0].name: "" -> Child1)");
        EXPECT_NE(writes[2].find("1 -> 9"), String::npos) << writes[2].c_str();
        EXPECT_EQ(writes[3], R"(elements[0].children[0].name: "" -> Child2)");

        ASSERT_TRUE(_history.RemoveListElement(*_scene, Canvas(), "elements", 1).has_value());
        RenameElement({0}, "Top3");
        EXPECT_EQ(Writes().size(), 5u) << "a list closes the paths below every list inside it";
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

    TEST_F(AgentChangesTest, AFieldIsLookedUpWithWhatStoodBeforeTheOldestCardUntilAllAreDecided) {
        MoveBoard("first", 5.0f);
        MoveBoard("editor", 6.0f);
        MoveBoard("second", 7.0f);
        _changes.Update();
        const uint64_t board = Node("Board").GetRuntimeId();
        const auto before = [this, board] {
            Vector<String> values;
            _changes.ForEachFieldChange(board, "TransformComponent", 0, [&values](const AgentChangeRow& row) { values.push_back(row.before); });
            return values;
        };

        EXPECT_TRUE(_changes.HasNodeChange(board));
        EXPECT_FALSE(_changes.HasNodeChange(Node("Cell").GetRuntimeId()));
        EXPECT_EQ(before(), (Vector<String>{"1"}));
        ExpectNoAllocations([this, board] {
            EXPECT_TRUE(_changes.HasNodeChange(board));
            _changes.ForEachFieldChange(board, "TransformComponent", 0, [](const AgentChangeRow&) {});
        });

        ASSERT_TRUE(_changes.Keep(Group(1).id));
        _changes.Update();
        EXPECT_EQ(before(), (Vector<String>{"6"})) << "the newer card stands after the person's value";
        ASSERT_EQ(_changes.Revert(Group(0).id), AgentSettleResult::Done);
        _changes.Update();
        EXPECT_FALSE(_changes.HasNodeChange(board));
        EXPECT_FALSE(_changes.HasNodeChanges());
        EXPECT_TRUE(before().empty());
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

    TEST_F(AgentChangesTest, TheWritesOfADocumentAreACardThatIsRevertedOrKept) {
        const Fuzz::MemoryDocument& document = AddDocument();
        Client("doc_set", R"({"document":"config:App","path":"i32","value":5})");
        Client("doc_set", R"({"document":"config:App","path":"text","value":"changed"})");
        Client("doc_set", R"({"document":"config:App","path":"i32","value":7})");

        ASSERT_EQ(Groups().size(), 1u);
        EXPECT_EQ(Group(0).document, "config:App");
        EXPECT_EQ(Group(0).path, "config/App.xml");
        EXPECT_EQ(Group(0).author, "tool");
        EXPECT_EQ(Group(0).block, AgentRevertBlock::None);
        ASSERT_EQ(Group(0).rows.size(), 2u);
        EXPECT_EQ(Group(0).rows[0].field, "i32");
        EXPECT_EQ(Group(0).rows[0].before, "-320000");
        EXPECT_EQ(Group(0).rows[0].after, "7");
        EXPECT_EQ(Group(0).rows[1].before, "hello");
        EXPECT_EQ(Group(0).rows[1].after, "changed");

        EXPECT_EQ(_changes.Revert(Group(0).id), AgentSettleResult::Done);
        EXPECT_EQ(_state.i32, -320000);
        EXPECT_EQ(_state.text, "hello");
        EXPECT_TRUE(Groups().empty());

        Client("doc_set", R"({"document":"config:App","path":"i32","value":9})");
        ASSERT_EQ(Groups().size(), 1u);
        EXPECT_TRUE(_changes.Keep(Group(0).id));
        EXPECT_TRUE(Groups().empty());
        EXPECT_TRUE(document.history.GetStep(0).kept);
        EXPECT_EQ(_state.i32, 9);
    }

    TEST_F(AgentChangesTest, TheRowsOfADocumentAreLookedUpByItsFile) {
        AddDocument();
        Client("doc_set", R"({"document":"config:App","path":"i32","value":5})");
        _changes.Update();
        const auto addresses = [this](StringView file) {
            Vector<String> found;
            _changes.ForEachFileChange(file, [&found](const AgentChangeRow& row) { found.push_back(row.field); });
            return found;
        };

        EXPECT_EQ(addresses("config/App.xml"), (Vector<String>{"i32"}));
        EXPECT_TRUE(addresses("config/Other.xml").empty());
        EXPECT_FALSE(_changes.HasNodeChanges()) << "a document's row is of no node";
    }

    TEST_F(AgentChangesTest, APutAndAListEditNameTheirAddressAloneAndAValueWrittenBackIsNoRow) {
        AddDocument();
        Client("doc_set", R"({"document":"config:App","path":"i32","value":1})");
        Client("doc_set", R"({"document":"config:App","path":"i32","value":-320000})");
        Client("doc_set", R"({"document":"config:App","path":"leaves[0].id","value":8})");
        Client("doc_put", R"({"document":"config:App","path":"leaf","value":{"id":9}})");
        Client("doc_list_insert", R"({"document":"config:App","path":"leaves","at":0})");
        Client("doc_set", R"({"document":"config:App","path":"leaves[0].id","value":4})");
        Client("doc_list_remove", R"({"document":"config:App","path":"leaves","at":1})");

        ASSERT_EQ(Groups().size(), 1u);
        const Vector<AgentChangeRow>& rows = Group(0).rows;
        ASSERT_EQ(rows.size(), 5u) << "the address of an element means another one after a list changed";
        EXPECT_EQ(rows[0].field, "leaves[0].id");
        EXPECT_EQ(rows[1].field, "leaf");
        EXPECT_FALSE(rows[1].hasValues);
        EXPECT_EQ(rows[2].action, EditAction::Add);
        EXPECT_EQ(rows[2].field, "leaves[0]");
        EXPECT_EQ(rows[3].field, "leaves[0].id");
        EXPECT_EQ(rows[3].after, "4");
        EXPECT_EQ(rows[4].action, EditAction::Remove);
        EXPECT_EQ(rows[4].field, "leaves[1]");
    }

    TEST_F(AgentChangesTest, APersonsStepOnTopBlocksADocumentsCardAndAClosedDocumentDropsIt) {
        Fuzz::MemoryDocument& document = AddDocument();
        Layer("tool", "Board", 1);
        Client("doc_set", R"({"document":"config:App","path":"i32","value":5})");
        ASSERT_EQ(Groups().size(), 2u);
        EXPECT_EQ(Group(0).document, "config:App") << "the card changed last is first";
        EXPECT_TRUE(Group(1).document.empty());
        const AgentChangeId read = Group(0).id;

        ContentAddress address;
        address.path = "i32";
        ASSERT_TRUE(document.Set(address, PropertyValue(int64_t{6})).has_value());

        EXPECT_EQ(_changes.Revert(read), AgentSettleResult::Blocked);
        EXPECT_EQ(Group(0).block, AgentRevertBlock::NewerStep);
        EXPECT_EQ(_state.i32, 6);

        document.opened = false;
        ASSERT_EQ(Groups().size(), 1u);
        EXPECT_TRUE(Group(0).document.empty());
        EXPECT_FALSE(_changes.Keep(read));
    }

    TEST_F(AgentChangesTest, AFileThatWasMadeOrDeletedCanOnlyBeKept) {
        Touch("config/Saved.xml", ControlFileChange::Edited);
        Touch("assets/made.png", ControlFileChange::PastUndo);
        _changes.Update();
        ASSERT_EQ(_changes.GetFiles().size(), 1u);
        EXPECT_EQ(_changes.GetFiles()[0].path, "assets/made.png");
        EXPECT_EQ(_changes.GetFiles()[0].author, "tool");
        const uint64_t read = _changes.GetFiles()[0].id;

        Touch("assets/made.png", ControlFileChange::Edited);
        EXPECT_FALSE(_changes.KeepFile(read)) << "a file changed again is another row";
        ASSERT_EQ(_changes.GetFiles().size(), 1u) << "a later save does not settle the file that was made";

        EXPECT_TRUE(_changes.KeepFile(_changes.GetFiles()[0].id));
        _changes.Update();
        EXPECT_TRUE(_changes.GetFiles().empty());

        Touch("assets/made.png", ControlFileChange::Edited);
        _changes.Update();
        EXPECT_TRUE(_changes.GetFiles().empty());
    }

    TEST_F(AgentChangesTest, TheLastCardOfAFileThatIsDecidedSettlesTheFileAndTheTabsCountWhatIsLeft) {
        _changes.Connect({&_history, [this] { return _active; }, &_documents, &_service.FileTouches(), [] { return String("config/Scenes.xml"); }});
        AddDocument();
        Client("doc_set", R"({"document":"config:App","path":"i32","value":5})");
        Touch("config/Scenes.xml", ControlFileChange::Edited);
        MoveBoard("tool", 5.0f);
        MoveBoard("editor", 6.0f);
        Layer("tool", "Cell", 4);
        _changes.Update();
        const auto nodes = [this] { return PanelRail::ChangeCountOf(EditorPanelIds::kSceneEditor, _changes); };
        const auto files = [this] { return PanelRail::ChangeCountOf(EditorPanelIds::kAssetBrowser, _changes); };
        const auto idOf = [this](bool ofScene, size_t skip) {
            for (const AgentChangeGroup& group : Groups()) {
                if (group.document.empty() == ofScene && skip-- == 0) {
                    return group.id;
                }
            }
            return AgentChangeId{};
        };
        EXPECT_EQ(nodes(), 2u);
        EXPECT_EQ(files(), 2u);

        ASSERT_TRUE(_changes.Keep(idOf(true, 1)));
        _changes.Update();
        EXPECT_EQ(nodes(), 1u);
        EXPECT_EQ(files(), 2u) << "another card of the scene waits";

        ASSERT_EQ(_changes.Revert(idOf(true, 0)), AgentSettleResult::Done);
        _changes.Update();
        EXPECT_EQ(nodes(), 0u);
        EXPECT_EQ(files(), 1u);

        ASSERT_TRUE(_changes.Keep(idOf(false, 0)));
        _changes.Update();
        EXPECT_EQ(files(), 0u);
    }

    TEST_F(AgentChangesTest, KeepAllKeepsSceneCardsADocumentsCardAndTheFileRows) {
        _changes.Connect({&_history, [this] { return _active; }, &_documents, &_service.FileTouches(), [] { return String("config/Scenes.xml"); }});
        AddDocument();
        Client("doc_set", R"({"document":"config:App","path":"i32","value":5})");
        MoveBoard("tool", 5.0f);
        MoveBoard("editor", 6.0f);
        Layer("tool", "Cell", 4);
        Touch("assets/made.png", ControlFileChange::PastUndo);

        EXPECT_EQ(_changes.KeepAll(), 4u);

        _changes.Update();
        EXPECT_FALSE(_changes.HasPending());
        EXPECT_EQ(_changes.CountChangedFiles(), 0u);
        EXPECT_EQ(_changes.KeepAll(), 0u);
    }

    TEST_F(AgentChangesTest, ASaveAsksForNoDecisionOfItsOwn) {
        _changes.Connect({&_history, [this] { return _active; }, &_documents, &_service.FileTouches(), [] { return String("config/Scenes.xml"); }});
        AddDocument();
        const auto files = [this] {
            _changes.Update();
            return _changes.CountChangedFiles();
        };
        const auto saveScene = [this] { Touch("config/Scenes.xml", ControlFileChange::Saved); };
        const auto saveConfig = [this] { Client("doc_save", R"({"document":"config:App"})"); };

        saveScene();
        saveConfig();
        EXPECT_EQ(files(), 0u) << "what was saved is the person's";

        Layer("tool", "Cell", 4);
        Client("doc_set", R"({"document":"config:App","path":"i32","value":5})");
        saveScene();
        saveConfig();
        EXPECT_EQ(files(), 2u) << "a card of each file waits";
        ASSERT_TRUE(_changes.Keep(Group(1).id));
        ASSERT_TRUE(_changes.Keep(Group(0).id));
        EXPECT_EQ(files(), 0u);

        saveScene();
        saveConfig();
        EXPECT_EQ(files(), 0u) << "a save after Keep takes no decision back";

        Layer("tool", "Cell", 5);
        saveScene();
        EXPECT_EQ(files(), 1u) << "a change made since the decision waits";
    }

    TEST_F(AgentChangesTest, ASavedFileStillWaitsAfterAPlayThatSetItsCardAside) {
        _changes.Connect({&_history, [this] { return _active; }, &_documents, &_service.FileTouches(), [] { return String("config/Scenes.xml"); }});
        Layer("tool", "Cell", 4);
        Touch("config/Scenes.xml", ControlFileChange::Saved);
        _changes.Update();

        _history.OpenTrial();
        _changes.Update();
        _history.DropTrial();
        _changes.Update();
        EXPECT_EQ(_changes.CountChangedFiles(), 1u);
    }

    TEST_F(AgentChangesTest, AnUpdateReadsNoFileOfADocument) {
        const Path base = AbsoluteNormalPath(TestTempDirectory("BagiEngineAgentChangesTest"));
        MakeEmptyDirectory(base);
        const Path file = base / "assets" / "water.material.xml";
        WriteFile(file, R"(<Material><parameters><item name="tint" x="0.5" y="0.5" z="0.5" w="1"/></parameters></Material>)");
        {
            FileSystem fileSystem;
            fileSystem.AddContentRoot(base);
            fileSystem.Initialize();
            ShaderLibrary shaders;
            MaterialDocumentSource materials(fileSystem, shaders, CoreManager::GetResourceManager());
            ContentDocuments documents;
            const ContentDocumentsHandle handle = documents.Add(materials);
            EditorDocuments panels;
            RegisterDocumentControl(_service, documents, panels, [] { return true; });
            _changes.Connect({&_history, [this] { return _active; }, &documents, nullptr});
            Client("doc_open", R"({"path":"assets/water.material.xml"})");
            Client("doc_set", R"({"document":"material:assets/water.material.xml","path":"parameters.tint.r","value":0.25})");
            ASSERT_EQ(Groups().size(), 1u);

            WriteFile(file, "<Material/>");
            ASSERT_EQ(Groups().size(), 1u) << "a read would have dropped the steps with the change of the file";

            EXPECT_EQ(_changes.Revert(Group(0).id), AgentSettleResult::Failed);
            EXPECT_TRUE(Groups().empty());
            _changes.Reset();
        }
        CoreManager::GetResourceManager().ClearCache();
        RemoveDirectory(base);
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
