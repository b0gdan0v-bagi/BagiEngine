// The control methods `undo`, `redo` and `history` over the edit history of the active scene, and the author a client's step carries.
// The scene row of `editor_state` reads SceneEditHistory::IsDirty() (SceneDocumentSource), which the `dirty` of these answers is too, so it follows an
// undo and a redo without a case of its own.

#include <BECore/Control/ControlActivity.h>
#include <BECore/Control/ControlClient.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneControlComponents.h>
#include <BECore/Scene/SceneControlGroup.h>
#include <BECore/Scene/SceneControlLists.h>
#include <BECore/Scene/SceneControlPut.h>
#include <BECore/Scene/SceneControlSnapshot.h>
#include <BECore/Scene/SceneControlStructure.h>
#include <BECore/Scene/SceneControlUndo.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeControl.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kUndoScenes = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Thing"><components>
      <component type="TransformComponent" x="1" y="2"/>
      <component type="RectComponent" width="3" height="4"/>
    </components></node>
    <node name="Hud"><components><component type="UICanvasComponent"><elements><element type="UIElement" name="Panel"/></elements></component></components></node>
    <node name="Group"><children>
      <node name="Cell" layer="1"/>
      <node name="Other"/>
    </children></node>
  </nodes></scene>
  <scene type="Scene" name="Second"><nodes><node name="Foreign"/></nodes></scene>
</scenes></SceneManager>)";

        class SceneControlUndoTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                XmlDeserializer deserializer;
                ASSERT_TRUE(deserializer.LoadFromString(kUndoScenes));
                _manager = New<SceneManager>();
                _manager->Deserialize(deserializer);
                ASSERT_FALSE(deserializer.HasErrors());
                _manager->Initialize();
                _scene = _manager->GetSceneByName("Main"_intern);
                _second = _manager->GetSceneByName("Second"_intern);
                ASSERT_NE(_scene, nullptr);
                ASSERT_NE(_second, nullptr);
                _active = _scene;
                // Outside the authoring mode a client may only name what the pool holds
                const PoolString fresh = "Fresh"_intern;
                ASSERT_FALSE(fresh.Empty());
                const auto provider = [this] { return _active; };
                RegisterSceneControl(_service, provider, {}, &_history);
                RegisterSceneNodeControl(_service, provider, &_history);
                RegisterSceneSnapshotControl(_service, provider);
                RegisterScenePutControl(_service, provider, [] { return false; }, _history);
                RegisterSceneStructureControl(_service, provider, [] { return false; }, _history);
                RegisterSceneComponentsControl(_service, provider, _history);
                RegisterSceneListsControl(_service, provider, _history);
                RegisterSceneUndoControl(_service, provider, _history);
                RegisterSceneGroupControl(_service, provider, _history);
                _client = _service.OpenLocalClient("tool");
            }

            void TearDown() override {
                _history.Clear();
                _manager.Reset();
            }

            ControlReply CallAs(const IntrusivePtr<ControlClient>& client, StringView method, StringView params = {}) {
                ControlReply reply;
                _service.Post(MakeRequestText(1, method, params), [&reply](const String& text) { reply = ControlReply(StringView(text)); }, client);
                _service.Drain();
                return reply;
            }

            ControlReply Call(StringView method, StringView params = {}) {
                return CallAs(_client, method, params);
            }

            void ExpectOk(StringView method, StringView params) {
                const ControlReply reply = Call(method, params);
                EXPECT_TRUE(reply.IsOk()) << String(method).c_str() << ": " << reply.ErrorMessage().c_str();
            }

            /// The whole scene as `scene_snapshot` writes it, runtime ids included
            String Snapshot() {
                const ControlReply reply = Call("scene_snapshot");
                EXPECT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
                return RawOf(reply.Result(), "snapshot");
            }

            SceneNode& Node(StringView name) {
                return Require(FindNodeBelow(_scene->GetRootNode(), name));
            }

            /// One write of the API of each family: fields, the layer, the tree, a component, a list element and a put. Seven steps
            void WriteSeveralThings() {
                ExpectOk("scene_set", R"({"node":"Thing","component":"TransformComponent","path":"x","value":7})");
                ExpectOk("scene_set_node", R"({"node":"Thing","layer":3})");
                ExpectOk("scene_add_node", R"({"name":"Fresh"})");
                ExpectOk("scene_add_component", R"({"node":"Thing","type":"TextComponent"})");
                ExpectOk("scene_list_insert", R"({"node":"Hud","component":"UICanvasComponent","path":"elements","type":"UIElement"})");
                ExpectOk("scene_remove_node", R"({"node":"Group/Other"})");
                const ControlReply snapshot = Call("scene_snapshot", R"({"node":"Group"})");
                String group = RawOf(snapshot.Result(), "snapshot");
                const size_t at = group.find(String(R"("layer":1)"));
                ASSERT_NE(at, String::npos);
                group.replace(at, 9, R"("layer":-7)");
                ExpectOk("scene_put", Format(R"({{"node":"Group","snapshot":{}}})", group));
            }

            ControlService _service;
            IntrusivePtr<SceneManager> _manager;
            Scene* _scene = nullptr;
            Scene* _second = nullptr;
            Scene* _active = nullptr;  // what the provider gives
            SceneEditHistory _history;
            IntrusivePtr<ControlClient> _client;
        };

    }  // namespace

    TEST_F(SceneControlUndoTest, UndoTakesBackWhatTheWritesOfTheApiDidAndRedoMakesItAgain) {
        _history.MarkSaved();
        const String before = Snapshot();

        WriteSeveralThings();
        const String after = Snapshot();
        ASSERT_NE(after, before);
        ASSERT_EQ(_history.GetSteps().GetStepCount(), 7u);

        const ControlReply undone = Call("undo", R"({"steps":7})");
        ASSERT_TRUE(undone.IsOk()) << undone.ErrorMessage().c_str();
        EXPECT_EQ(RawOf(undone.Result(), "applied"), "7");
        EXPECT_EQ(Snapshot(), before) << "the runtime ids are back too";
        EXPECT_EQ(BoolOf(undone.Result(), "dirty"), false) << "the saved point";

        const ControlReply redone = Call("redo", R"({"steps":7})");
        ASSERT_TRUE(redone.IsOk()) << redone.ErrorMessage().c_str();
        EXPECT_EQ(Snapshot(), after);
        EXPECT_EQ(BoolOf(redone.Result(), "dirty"), true);

        // One at a time, from the newest
        for (size_t step = 0; step < 7; ++step) {
            ASSERT_EQ(RawOf(Call("undo").Result(), "applied"), "1");
        }
        EXPECT_EQ(Snapshot(), before);
    }

    TEST_F(SceneControlUndoTest, TheAnswerSaysWhatTheHistoryHoldsAfterTheCall) {
        ExpectOk("scene_set_node", R"({"node":"Thing","layer":3})");
        ExpectOk("scene_set_node", R"({"node":"Thing","layer":4})");
        ExpectOk("scene_set_node", R"({"node":"Thing","layer":5})");

        EXPECT_EQ(Call("undo", R"({"steps":2})").Result().Raw(), R"({"applied":2,"canRedo":true,"canUndo":true,"count":3,"dirty":true,"dropped":false,"position":1,"scene":"Main"})");
        EXPECT_EQ(Call("redo").Result().Raw(), R"({"applied":1,"canRedo":true,"canUndo":true,"count":3,"dirty":true,"dropped":false,"position":2,"scene":"Main"})");
        EXPECT_EQ(Call("redo").Result().Raw(), R"({"applied":1,"canRedo":false,"canUndo":true,"count":3,"dirty":true,"dropped":false,"position":3,"scene":"Main"})");
    }

    TEST_F(SceneControlUndoTest, MoreStepsThanTheStackHoldsApplyWhatIsThereAndNothingToDoIsNoError) {
        for (const StringView method : {"undo", "redo"}) {
            const ControlReply none = Call(method, R"({"steps":256})");
            ASSERT_TRUE(none.IsOk()) << none.ErrorMessage().c_str();
            EXPECT_EQ(RawOf(none.Result(), "applied"), "0");
            EXPECT_EQ(BoolOf(none.Result(), "canUndo"), false);
            EXPECT_EQ(BoolOf(none.Result(), "dirty"), false);
        }
        const uint64_t before = Node("Thing").GetRuntimeId();
        ExpectOk("scene_set_node", R"({"node":"Thing","layer":3})");
        ExpectOk("scene_set_node", R"({"node":"Thing","layer":4})");

        EXPECT_EQ(RawOf(Call("undo", R"({"steps":256})").Result(), "applied"), "2");
        EXPECT_EQ(RawOf(Call("undo").Result(), "applied"), "0");
        EXPECT_EQ(Node("Thing").GetRuntimeId(), before);
        EXPECT_EQ(Node("Thing").GetLayer(), 0);
        EXPECT_EQ(RawOf(Call("redo", R"({"steps":256})").Result(), "applied"), "2");
        EXPECT_EQ(Node("Thing").GetLayer(), 4);
    }

    TEST_F(SceneControlUndoTest, AStepsParamOutOfRangeOrOfTheWrongTypeIsInvalid) {
        ExpectOk("scene_set_node", R"({"node":"Thing","layer":3})");
        for (const StringView method : {"undo", "redo"}) {
            for (const StringView params : {R"({"steps":0})", R"({"steps":-1})", R"({"steps":257})", R"({"steps":1.5})", R"({"steps":"2"})", R"({"steps":null})", R"({"steps":true})"}) {
                EXPECT_EQ(Call(method, params).ErrorCode(), "invalid_params") << String(method).c_str() << " " << String(params).c_str();
            }
        }
        for (const StringView params : {R"({"limit":0})", R"({"limit":257})", R"({"limit":"3"})"}) {
            EXPECT_EQ(Call("history", params).ErrorCode(), "invalid_params") << String(params).c_str();
        }
        EXPECT_EQ(_history.GetSteps().GetPosition(), 1u) << "a refused call moved nothing";
    }

    TEST_F(SceneControlUndoTest, HistoryListsTheNewestStepsOldestFirstWithTheirAuthors) {
        const IntrusivePtr<ControlClient> unnamed = _service.OpenLocalClient("");
        ExpectOk("scene_set_node", R"({"node":"Thing","layer":3})");
        ASSERT_TRUE(CallAs(unnamed, "scene_add_node", R"({"name":"Fresh"})").IsOk());
        // What an inspector does: no call runs
        ASSERT_TRUE(_history.RenameNode(*_scene, Node("Cell"), "Renamed"_intern));

        const ControlReply reply = Call("history");
        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        EXPECT_EQ(reply.Result().Raw(), Format(R"({{"canRedo":false,"canUndo":true,"count":3,"dirty":true,"group":null,"position":3,"saved":0,"scene":"Main","steps":[)"
                                               R"({{"applied":true,"author":"tool","index":0,"label":"Set the layer of Thing"}},)"
                                               R"({{"applied":true,"author":"client {}","index":1,"label":"Add Fresh"}},)"
                                               R"({{"applied":true,"author":"editor","index":2,"label":"Rename to Renamed"}}],"truncated":false}})",
                                               unnamed->GetId()));
    }

    TEST_F(SceneControlUndoTest, AFieldStepListsTheNodeTheComponentAndBothSidesOfTheField) {
        ExpectOk("scene_add_component", R"({"node":"Group/Cell","type":"TransformComponent"})");
        ExpectOk("scene_set", R"({"node":"Group/Cell","component":"TransformComponent","path":"x","value":7})");
        ExpectOk("scene_set_node", R"({"node":"Thing","layer":3})");

        const ControlReply reply = Call("history");
        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        Vector<JsonView> steps;
        for (const JsonView step : MemberOf(reply.Result(), "steps").Items()) {
            steps.push_back(step);
        }
        ASSERT_EQ(steps.size(), 3u);
        EXPECT_EQ(RawOf(steps[1], "component"), R"("TransformComponent")");
        EXPECT_EQ(RawOf(steps[1], "node"), R"("Group/Cell")");
        Vector<JsonView> edits;
        for (const JsonView edit : MemberOf(steps[1], "edits").Items()) {
            edits.push_back(edit);
        }
        ASSERT_EQ(edits.size(), 1u);
        EXPECT_EQ(RawOf(edits[0], "path"), R"("x")");
        EXPECT_NE(RawOf(edits[0], "before"), RawOf(edits[0], "after"));
        EXPECT_NE(RawOf(edits[0], "after").find('7'), String::npos) << RawOf(edits[0], "after").c_str();
        EXPECT_TRUE(RawOf(edits[0], "truncated").empty());
        for (const size_t other : {size_t{0}, size_t{2}}) {
            EXPECT_TRUE(RawOf(steps[other], "node").empty()) << "a step of another kind keeps its label alone";
            EXPECT_TRUE(RawOf(steps[other], "edits").empty());
        }
    }

    TEST_F(SceneControlUndoTest, AStepOverTwoComponentsListsTheEditsOfTheOneItNamesAndCountsTheOthers) {
        ExpectOk("scene_add_component", R"({"node":"Group/Cell","type":"TransformComponent"})");
        ExpectOk("edit_begin", R"({"label":"Two"})");
        ExpectOk("scene_set", R"({"node":"Thing","component":"TransformComponent","path":"x","value":7})");
        ExpectOk("scene_set", R"({"node":"Group/Cell","component":"TransformComponent","path":"y","value":8})");
        ExpectOk("scene_set", R"({"node":"Thing","component":"RectComponent","path":"width","value":9})");
        ExpectOk("edit_commit", "{}");

        const ControlReply reply = Call("history", R"({"limit":1})");

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        const JsonView step = *MemberOf(reply.Result(), "steps").Items().begin();
        EXPECT_EQ(RawOf(step, "node"), R"("Thing")");
        EXPECT_EQ(RawOf(step, "component"), R"("TransformComponent")");
        Vector<String> paths;
        for (const JsonView edit : MemberOf(step, "edits").Items()) {
            paths.push_back(RawOf(edit, "path"));
        }
        EXPECT_EQ(paths, Vector<String>{R"("x")"});
        EXPECT_EQ(RawOf(step, "editsOmitted"), "2");
    }

    TEST_F(SceneControlUndoTest, AStepThatRenamesAndWritesListsTheFieldsOfTheComponentAlone) {
        const PoolString known = "Renamed"_intern;
        ASSERT_FALSE(known.Empty());
        ExpectOk("edit_begin", R"({"label":"Both"})");
        ExpectOk("scene_rename_node", R"({"node":"Group/Other","name":"Renamed"})");
        ExpectOk("scene_set_node", R"({"node":"Thing","layer":2})");
        ExpectOk("scene_set", R"({"node":"Thing","component":"TransformComponent","path":"x","value":7})");
        ExpectOk("edit_commit", "{}");

        const ControlReply reply = Call("history", R"({"limit":1})");

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        const JsonView step = *MemberOf(reply.Result(), "steps").Items().begin();
        EXPECT_EQ(RawOf(step, "node"), R"("Thing")");
        Vector<String> paths;
        for (const JsonView edit : MemberOf(step, "edits").Items()) {
            paths.push_back(RawOf(edit, "path"));
        }
        EXPECT_EQ(paths, Vector<String>{R"("x")"});
        EXPECT_TRUE(RawOf(step, "editsOmitted").empty());
    }

    TEST_F(SceneControlUndoTest, AStepOfARemovedNodeListsNoNode) {
        ExpectOk("scene_set", R"({"node":"Thing","component":"TransformComponent","path":"x","value":7})");
        ASSERT_TRUE(_history.RemoveNode(*_scene, Node("Thing")));

        const ControlReply reply = Call("history");
        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        const JsonView step = *MemberOf(reply.Result(), "steps").Items().begin();
        EXPECT_EQ(RawOf(step, "component"), R"("TransformComponent")");
        EXPECT_TRUE(RawOf(step, "node").empty());
        EXPECT_FALSE(RawOf(step, "edits").empty());
    }

    TEST_F(SceneControlUndoTest, AStepListsAtMostSomeEditsAndCutsLongValues) {
        ExpectOk("scene_add_component", R"({"node":"Thing","type":"TextComponent"})");
        const String longText(200, 'a');
        ExpectOk("scene_set", Format(R"({{"node":"Thing","component":"TextComponent","path":"text","value":"{}"}})", longText));

        const ControlReply reply = Call("history");
        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        const String steps = RawOf(reply.Result(), "steps");
        EXPECT_NE(steps.find(R"("truncated":true)"), String::npos) << steps.c_str();
        EXPECT_EQ(steps.find(longText), String::npos) << "the value is cut";
    }

    TEST_F(SceneControlUndoTest, AStepOverTheLimitListsTheFirstEditsAndCountsTheRest) {
        ExpectOk("scene_add_component", R"({"node":"Thing","type":"TextComponent"})");
        ExpectOk("edit_begin", R"({"label":"Many"})");
        for (const StringView field : {"fontWeight", "fontSize", "wrap", "lineSpacing", "minFontSize", "outlineWidth", "shadowOffsetX", "shadowOffsetY", "text"}) {
            const char* const value = field == "wrap" ? "false" : field == "text" ? R"("x")" : "9";
            ExpectOk("scene_set", Format(R"({{"node":"Thing","component":"TextComponent","path":"{}","value":{}}})", field, value));
        }
        ExpectOk("edit_commit", "{}");

        const ControlReply reply = Call("history", R"({"limit":1})");
        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        const JsonView step = *MemberOf(reply.Result(), "steps").Items().begin();
        size_t listed = 0;
        for ([[maybe_unused]] const JsonView edit : MemberOf(step, "edits").Items()) {
            ++listed;
        }
        EXPECT_EQ(listed, 8u);
        EXPECT_EQ(RawOf(step, "editsOmitted"), "1");
    }

    TEST_F(SceneControlUndoTest, TheLimitKeepsTheNewestStepsAndSaysSoAndTheAppliedFlagFollowsThePosition) {
        for (int32_t layer = 1; layer <= 5; ++layer) {
            ExpectOk("scene_set_node", Format(R"({{"node":"Thing","layer":{}}})", layer));
        }
        _history.MarkSaved();
        ASSERT_EQ(RawOf(Call("undo", R"({"steps":2})").Result(), "applied"), "2");

        const ControlReply reply = Call("history", R"({"limit":3})");
        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        const JsonView result = reply.Result();
        EXPECT_EQ(RawOf(result, "truncated"), "true");
        EXPECT_EQ(RawOf(result, "count"), "5");
        EXPECT_EQ(RawOf(result, "position"), "3");
        EXPECT_EQ(RawOf(result, "saved"), "5");
        EXPECT_EQ(BoolOf(result, "dirty"), true);
        Vector<String> shown;
        for (const JsonView step : MemberOf(result, "steps").Items()) {
            shown.push_back(Format("{}{}", RawOf(step, "index"), BoolOf(step, "applied").value_or(false) ? "+" : "-"));
        }
        EXPECT_EQ(shown, (Vector<String>{"2+", "3-", "4-"}));

        EXPECT_EQ(RawOf(Call("history", R"({"limit":256})").Result(), "truncated"), "false");
        EXPECT_EQ(BoolOf(Call("redo", R"({"steps":2})").Result(), "dirty"), false) << "back at the saved point";
    }

    TEST_F(SceneControlUndoTest, TheSavedPositionIsNullOnceNoStepLeadsBackToIt) {
        ExpectOk("scene_set_node", R"({"node":"Thing","layer":3})");
        ExpectOk("scene_set_node", R"({"node":"Thing","layer":4})");
        _history.MarkSaved();
        EXPECT_EQ(RawOf(Call("history").Result(), "saved"), "2");

        ASSERT_EQ(RawOf(Call("undo").Result(), "applied"), "1");
        ExpectOk("scene_set_node", R"({"node":"Thing","layer":9})");

        const ControlReply reply = Call("history");
        EXPECT_EQ(RawOf(reply.Result(), "saved"), "null") << "the redo tail that led to it is gone";
        EXPECT_EQ(BoolOf(reply.Result(), "dirty"), true);
    }

    TEST_F(SceneControlUndoTest, HistoryIsReadOnlyAndQuietWhileUndoAndRedoAreInTheJournal) {
        ExpectOk("scene_set_node", R"({"node":"Thing","layer":3})");
        const uint64_t version = _history.Version();
        const size_t entries = _service.Activity().Size();

        ASSERT_TRUE(Call("history").IsOk());
        EXPECT_EQ(_service.Activity().Size(), entries);
        EXPECT_EQ(_history.Version(), version);

        ASSERT_TRUE(Call("undo").IsOk());
        ASSERT_TRUE(Call("redo").IsOk());
        ASSERT_EQ(_service.Activity().Size(), entries + 2);
        EXPECT_EQ(_service.Activity().At(entries).method, "undo");
    }

    TEST_F(SceneControlUndoTest, AHistoryBoundToAnotherSceneIsNotTouched) {
        ExpectOk("scene_set_node", R"({"node":"Thing","layer":3})");
        _active = _second;
        const uint64_t version = _history.Version();

        const ControlReply undone = Call("undo");
        ASSERT_TRUE(undone.IsOk()) << undone.ErrorMessage().c_str();
        EXPECT_EQ(undone.Result().Raw(), R"({"applied":0,"canRedo":false,"canUndo":false,"count":0,"dirty":false,"dropped":false,"position":0,"scene":"Second"})");
        EXPECT_EQ(Call("redo").Result().Raw(), undone.Result().Raw());
        EXPECT_EQ(Call("history").Result().Raw(), R"({"canRedo":false,"canUndo":false,"count":0,"dirty":false,"group":null,"position":0,"saved":null,"scene":"Second","steps":[],"truncated":false})");

        EXPECT_TRUE(_history.IsBoundTo(*_scene)) << "no call bound it to the other scene";
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 1u);
        EXPECT_EQ(_history.GetSteps().GetPosition(), 1u);
        EXPECT_EQ(_history.Version(), version);
        EXPECT_EQ(Node("Thing").GetLayer(), 3);
    }

    TEST_F(SceneControlUndoTest, WithNoSceneEveryMethodAnswersNoScene) {
        _active = nullptr;
        for (const StringView method : {"undo", "redo", "history"}) {
            EXPECT_EQ(Call(method).ErrorCode(), "no_scene") << String(method).c_str();
        }
    }

    TEST_F(SceneControlUndoTest, AStepThatAnOutsideChangeMadeImpossibleIsDropped) {
        ExpectOk("scene_set", R"({"node":"Thing","component":"TransformComponent","path":"x","value":7})");
        ExpectOk("scene_set_node", R"({"node":"Group/Cell","layer":4})");
        _scene->GetRootNode().RemoveChild(&Node("Thing"));

        const ControlReply reply = Call("undo", R"({"steps":2})");

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        EXPECT_EQ(BoolOf(reply.Result(), "dropped"), true);
        EXPECT_EQ(RawOf(reply.Result(), "applied"), "2");
        EXPECT_EQ(Node("Cell").GetLayer(), 1);
        EXPECT_EQ(RawOf(Call("history").Result(), "count"), "1");
    }

    TEST_F(SceneControlUndoTest, UndoAndRedoAreRefusedWhileAGroupIsOpenAndTheHistoryNamesIt) {
        ExpectOk("scene_set_node", R"({"node":"Thing","layer":3})");
        ExpectOk("edit_begin", R"({"label":"Open"})");
        ExpectOk("scene_set_node", R"({"node":"Thing","layer":4})");

        for (const StringView method : {"undo", "redo"}) {
            EXPECT_EQ(Call(method).ErrorCode(), "edit_open") << String(method).c_str();
        }
        EXPECT_EQ(Node("Thing").GetLayer(), 4);
        EXPECT_EQ(RawOf(Call("history").Result(), "group"), Format(R"({{"author":"tool","edits":1,"label":"Open","owner":{}}})", _client->GetId()));
        ExpectOk("edit_commit", "");
    }

    TEST_F(SceneControlUndoTest, ATrialAnswersItsOwnHistory) {
        ExpectOk("scene_set_node", R"({"node":"Thing","layer":3})");
        _history.OpenTrial();
        EXPECT_EQ(RawOf(Call("history").Result(), "count"), "0");

        ExpectOk("scene_set_node", R"({"node":"Thing","layer":8})");
        EXPECT_EQ(RawOf(Call("history").Result(), "count"), "1");
        ASSERT_EQ(RawOf(Call("undo", R"({"steps":9})").Result(), "applied"), "1");
        EXPECT_EQ(Node("Thing").GetLayer(), 3) << "only the step of the trial";

        _history.DropTrial();
        EXPECT_EQ(RawOf(Call("history").Result(), "count"), "1");
    }

    TEST_F(SceneControlUndoTest, TheAuthorOfAStepIsTheNameTheClientHadAtItsTime) {
        ExpectOk("scene_set_node", R"({"node":"Thing","layer":3})");
        _service.RenameClient(*_client, "renamed");
        ExpectOk("scene_set_node", R"({"node":"Thing","layer":4})");

        EXPECT_EQ(_history.GetSteps().GetStep(0).author, "tool");
        EXPECT_EQ(_history.GetSteps().GetStep(1).author, "renamed");
    }

    TEST_F(SceneControlUndoTest, TheIdOfTheActiveScenesDocumentIsTheSceneAsWithNoDocument) {
        ExpectOk("scene_set_node", R"({"node":"Thing","layer":3})");
        ExpectOk("scene_set_node", R"({"node":"Thing","layer":4})");
        const String listed = String(Call("history").Result().Raw());

        EXPECT_EQ(String(Call("history", R"({"document":"scene:Main"})").Result().Raw()), listed);
        const ControlReply undone = Call("undo", R"({"document":"scene:Main"})");
        ASSERT_TRUE(undone.IsOk()) << undone.ErrorMessage().c_str();
        EXPECT_EQ(IntOf(undone.Result(), "applied"), Optional<int64_t>(1));
        EXPECT_EQ(StringOf(undone.Result(), "scene"), "Main");
        EXPECT_EQ(IntOf(Call("redo", R"({"document":"scene:Main","steps":5})").Result(), "applied"), Optional<int64_t>(1));
    }

    TEST_F(SceneControlUndoTest, AnotherScenesDocumentIsUnknownAndANonStringIsInvalid) {
        ExpectOk("scene_set_node", R"({"node":"Thing","layer":3})");

        for (const StringView method : {"undo", "redo", "history"}) {
            EXPECT_EQ(Call(method, R"({"document":"scene:Second"})").ErrorCode(), "unknown_document") << method.data();
            EXPECT_EQ(Call(method, R"({"document":3})").ErrorCode(), "invalid_params") << method.data();
            // No documents are registered here: any other kind is refused as the doc methods refuse it outside the editor
            EXPECT_EQ(Call(method, R"({"document":"config:App"})").ErrorCode(), "not_editor") << method.data();
        }
        EXPECT_EQ(_history.GetSteps().GetPosition(), 1u);
    }

}  // namespace BECore::Tests
