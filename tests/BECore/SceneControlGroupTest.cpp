// The control methods `edit_begin`, `edit_commit` and `edit_rollback` and the gate that keeps an open group to its owner, over the history of a scene of
// the test, with two local clients. The history's own rules of a group (nesting, a Play, a bind) are in SceneEditHistoryTest.cpp.

#include <BECore/Control/ControlActivity.h>
#include <BECore/Control/ControlCall.h>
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

        constexpr const char* kGroupScenes = R"(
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

        /// The methods of the gate's list of writes that this fixture does not register for real: a stub that counts the calls that reach it
        constexpr StringView kStubbed[] = {"doc_set", "artgen_accept", "doc_save", "scene_save"};

        class SceneControlGroupTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                XmlDeserializer deserializer;
                ASSERT_TRUE(deserializer.LoadFromString(kGroupScenes));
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
                for (const StringView method : kStubbed) {
                    _service.RegisterHandler(method, [this](ControlCall& call) {
                        ++_stubCalls;
                        call.ReplyEmpty();
                    });
                }
                _alpha = _service.OpenLocalClient("alpha");
                _beta = _service.OpenLocalClient("beta");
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

            ControlReply Alpha(StringView method, StringView params = {}) {
                return CallAs(_alpha, method, params);
            }

            ControlReply Beta(StringView method, StringView params = {}) {
                return CallAs(_beta, method, params);
            }

            void ExpectOk(const IntrusivePtr<ControlClient>& client, StringView method, StringView params) {
                const ControlReply reply = CallAs(client, method, params);
                EXPECT_TRUE(reply.IsOk()) << String(method).c_str() << ": " << reply.ErrorMessage().c_str();
            }

            /// The whole scene as `scene_snapshot` writes it, runtime ids included
            String Snapshot() {
                const ControlReply reply = Beta("scene_snapshot");
                EXPECT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
                return RawOf(reply.Result(), "snapshot");
            }

            SceneNode& Node(StringView name) {
                return Require(FindNodeBelow(_scene->GetRootNode(), name));
            }

            /// One write of the API of each family as @p client: fields, the layer, the tree, a component, a list element and a put. Seven edits
            void WriteSeveralThings(const IntrusivePtr<ControlClient>& client) {
                ExpectOk(client, "scene_set", R"({"node":"Thing","component":"TransformComponent","path":"x","value":7})");
                ExpectOk(client, "scene_set_node", R"({"node":"Thing","layer":3})");
                ExpectOk(client, "scene_add_node", R"({"name":"Fresh"})");
                ExpectOk(client, "scene_add_component", R"({"node":"Thing","type":"TextComponent"})");
                ExpectOk(client, "scene_list_insert", R"({"node":"Hud","component":"UICanvasComponent","path":"elements","type":"UIElement"})");
                ExpectOk(client, "scene_remove_node", R"({"node":"Group/Other"})");
                const ControlReply snapshot = CallAs(client, "scene_snapshot", R"({"node":"Group"})");
                String group = RawOf(snapshot.Result(), "snapshot");
                const size_t at = group.find(String(R"("layer":1)"));
                ASSERT_NE(at, String::npos);
                group.replace(at, 9, R"("layer":-7)");
                ExpectOk(client, "scene_put", Format(R"({{"node":"Group","snapshot":{}}})", group));
            }

            ControlService _service;
            IntrusivePtr<SceneManager> _manager;
            Scene* _scene = nullptr;
            Scene* _second = nullptr;
            Scene* _active = nullptr;  // what the provider gives
            SceneEditHistory _history;
            IntrusivePtr<ControlClient> _alpha;
            IntrusivePtr<ControlClient> _beta;
            int _stubCalls = 0;
        };

    }  // namespace

    TEST_F(SceneControlGroupTest, TheWritesOfAGroupAreOneStepOfItsLabelAndOpenerThatOneUndoTakesBackAndOneRedoMakesAgain) {
        _history.MarkSaved();
        const String before = Snapshot();

        const ControlReply begun = Alpha("edit_begin", R"({"label":"Layout pass"})");
        ASSERT_TRUE(begun.IsOk()) << begun.ErrorMessage().c_str();
        EXPECT_EQ(begun.Result().Raw(), R"({"author":"alpha","label":"Layout pass","scene":"Main"})");
        WriteSeveralThings(_alpha);
        const String after = Snapshot();
        ASSERT_NE(after, before);
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 0u) << "nothing is a step until the group ends";
        EXPECT_TRUE(_history.IsDirty());

        const ControlReply committed = Alpha("edit_commit");
        ASSERT_TRUE(committed.IsOk()) << committed.ErrorMessage().c_str();
        EXPECT_EQ(committed.Result().Raw(), R"({"canRedo":false,"canUndo":true,"count":1,"dirty":true,"label":"Layout pass","position":1,"recorded":true,"scene":"Main"})");
        ASSERT_EQ(_history.GetSteps().GetStepCount(), 1u);
        EXPECT_EQ(_history.GetSteps().GetStep(0).label, "Layout pass");
        EXPECT_EQ(_history.GetSteps().GetStep(0).author, "alpha");

        // Any client may undo it once the group is over
        const ControlReply undone = Beta("undo");
        ASSERT_TRUE(undone.IsOk()) << undone.ErrorMessage().c_str();
        EXPECT_EQ(RawOf(undone.Result(), "applied"), "1");
        EXPECT_EQ(Snapshot(), before);
        EXPECT_EQ(BoolOf(undone.Result(), "dirty"), false);
        ASSERT_TRUE(Beta("redo").IsOk());
        EXPECT_EQ(Snapshot(), after);
    }

    TEST_F(SceneControlGroupTest, TheStepIsTheOpenersWhoeverWritesFirst) {
        ExpectOk(_alpha, "edit_begin", R"({"label":"Mine"})");
        ExpectOk(_alpha, "scene_set_node", R"({"node":"Thing","layer":3})");
        ASSERT_TRUE(Alpha("edit_commit").IsOk());

        EXPECT_EQ(_history.GetSteps().GetStep(0).author, "alpha");
    }

    TEST_F(SceneControlGroupTest, ARollbackRestoresTheSceneExactlyLeavesNoStepAndKeepsTheRedoTail) {
        ExpectOk(_alpha, "scene_set_node", R"({"node":"Thing","layer":3})");
        ExpectOk(_alpha, "scene_set_node", R"({"node":"Thing","layer":4})");
        _history.MarkSaved();
        ASSERT_TRUE(Alpha("undo").IsOk());
        const String before = Snapshot();
        const bool dirtyBefore = _history.IsDirty();
        const uint64_t idBefore = Node("Thing").GetRuntimeId();

        ExpectOk(_alpha, "edit_begin", R"({"label":"Try"})");
        WriteSeveralThings(_alpha);
        ASSERT_NE(Snapshot(), before);
        const ControlReply rolledBack = Alpha("edit_rollback");

        ASSERT_TRUE(rolledBack.IsOk()) << rolledBack.ErrorMessage().c_str();
        EXPECT_EQ(rolledBack.Result().Raw(), R"({"canRedo":true,"canUndo":true,"count":2,"dirty":true,"dropped":false,"label":"Try","position":1,"restored":true,"scene":"Main"})");
        EXPECT_EQ(Snapshot(), before) << "the runtime ids are back too";
        EXPECT_EQ(Node("Thing").GetRuntimeId(), idBefore);
        EXPECT_EQ(_history.IsDirty(), dirtyBefore);
        EXPECT_EQ(_history.GetOpenGroup(), nullptr);
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 2u);
        EXPECT_EQ(_history.GetSteps().GetPosition(), 1u);
        EXPECT_TRUE(Alpha("redo").IsOk()) << "the redo tail is still there";
        EXPECT_EQ(Node("Thing").GetLayer(), 4);
    }

    TEST_F(SceneControlGroupTest, ARollbackOfACleanSceneLeavesItClean) {
        _history.MarkSaved();
        ExpectOk(_alpha, "edit_begin", R"({"label":"Try"})");
        ExpectOk(_alpha, "scene_set_node", R"({"node":"Thing","layer":3})");
        EXPECT_TRUE(_history.IsDirty());

        const ControlReply rolledBack = Alpha("edit_rollback");

        ASSERT_TRUE(rolledBack.IsOk()) << rolledBack.ErrorMessage().c_str();
        EXPECT_EQ(BoolOf(rolledBack.Result(), "dirty"), false);
        EXPECT_FALSE(_history.IsDirty());
    }

    TEST_F(SceneControlGroupTest, AnEmptyGroupCommitsWithNoStepAndKeepsTheRedoTailAndRollsBackWithNothingRestored) {
        ExpectOk(_alpha, "scene_set_node", R"({"node":"Thing","layer":3})");
        ASSERT_TRUE(Alpha("undo").IsOk());

        ExpectOk(_alpha, "edit_begin", R"({"label":"Nothing"})");
        const ControlReply committed = Alpha("edit_commit");
        ASSERT_TRUE(committed.IsOk()) << committed.ErrorMessage().c_str();
        EXPECT_EQ(BoolOf(committed.Result(), "recorded"), false);
        EXPECT_EQ(BoolOf(committed.Result(), "canRedo"), true);
        EXPECT_EQ(RawOf(committed.Result(), "count"), "1");

        ExpectOk(_alpha, "edit_begin", R"({"label":"Nothing"})");
        const ControlReply rolledBack = Alpha("edit_rollback");
        ASSERT_TRUE(rolledBack.IsOk()) << rolledBack.ErrorMessage().c_str();
        EXPECT_EQ(BoolOf(rolledBack.Result(), "restored"), false);
        EXPECT_EQ(BoolOf(rolledBack.Result(), "canRedo"), true);
        EXPECT_EQ(_history.GetOpenGroup(), nullptr);
    }

    TEST_F(SceneControlGroupTest, AGroupAlreadyOpenIsRefusedToTheSameClientAndToAnotherWhoIsToldWhoseItIs) {
        ExpectOk(_alpha, "edit_begin", R"({"label":"First"})");

        EXPECT_EQ(Alpha("edit_begin", R"({"label":"Again"})").ErrorCode(), "edit_open");
        const ControlReply refused = Beta("edit_begin", R"({"label":"Other"})");
        EXPECT_EQ(refused.ErrorCode(), "edit_open");
        const String message = refused.ErrorMessage();
        EXPECT_NE(message.find("alpha"), String::npos) << message.c_str();
        EXPECT_NE(message.find("First"), String::npos) << message.c_str();
        ASSERT_NE(_history.GetOpenGroup(), nullptr);
        EXPECT_EQ(_history.GetOpenGroup()->label, "First");
    }

    TEST_F(SceneControlGroupTest, AClientNameIsPutInTheMessageAndNeverReadAsAFormat) {
        _service.RenameClient(*_alpha, "{} {0} %s");
        ExpectOk(_alpha, "edit_begin", R"({"label":"{}"})");

        const ControlReply refused = Beta("scene_set_node", R"({"node":"Thing","layer":3})");

        EXPECT_EQ(refused.ErrorCode(), "edit_open");
        EXPECT_NE(refused.ErrorMessage().find("{} {0} %s"), String::npos) << refused.ErrorMessage().c_str();
    }

    TEST_F(SceneControlGroupTest, AnotherClientsWriteIsRefusedWhateverTheMethodAndChangesNothingWhileTheOwnersGoIn) {
        // Every name of the gate's list must be a registered method, or the call below is unknown_method
        const StringView writes[] = {"scene_set",           "scene_set_node",         "scene_add_node",    "scene_remove_node", "scene_move_node", "scene_rename_node",
                                     "scene_add_component", "scene_remove_component", "scene_list_insert", "scene_list_remove", "scene_put",       "doc_set",
                                     "artgen_accept"};
        _history.MarkSaved();
        ExpectOk(_alpha, "edit_begin", R"({"label":"Mine"})");
        ExpectOk(_alpha, "scene_set_node", R"({"node":"Thing","layer":3})");
        const String snapshot = Snapshot();

        for (const StringView method : writes) {
            EXPECT_EQ(Beta(method, "{}").ErrorCode(), "edit_open") << String(method).c_str();
        }
        EXPECT_EQ(Snapshot(), snapshot);
        EXPECT_EQ(_stubCalls, 0);

        ExpectOk(_alpha, "scene_set_node", R"({"node":"Thing","layer":4})");
        ExpectOk(_alpha, "doc_set", "{}");
        EXPECT_EQ(_stubCalls, 1);
        ASSERT_NE(_history.GetOpenGroup(), nullptr);
        EXPECT_EQ(_history.GetOpenGroup()->GetEditCount(), 2u);
    }

    TEST_F(SceneControlGroupTest, UndoRedoAndTheSavesAreRefusedToEveryoneTheOwnerIncludedWhileReadsAreOpenToAll) {
        ExpectOk(_alpha, "scene_set_node", R"({"node":"Thing","layer":3})");
        ExpectOk(_alpha, "edit_begin", R"({"label":"Mine"})");

        for (const IntrusivePtr<ControlClient>& client : {_alpha, _beta}) {
            for (const StringView method : {"undo", "redo", "scene_save", "doc_save"}) {
                EXPECT_EQ(CallAs(client, method).ErrorCode(), "edit_open") << String(method).c_str() << " by " << client->GetName().c_str();
            }
        }
        EXPECT_EQ(_stubCalls, 0);
        EXPECT_EQ(Node("Thing").GetLayer(), 3);
        for (const StringView method : {"history", "scene_snapshot"}) {
            EXPECT_TRUE(Beta(method).IsOk()) << String(method).c_str();
        }
        EXPECT_TRUE(Beta("scene_tree").IsOk());

        ASSERT_TRUE(Alpha("edit_commit").IsOk());
        EXPECT_TRUE(Beta("scene_save").IsOk()) << "the group is over";
        EXPECT_EQ(_stubCalls, 1);
    }

    TEST_F(SceneControlGroupTest, HistoryShowsTheOpenGroupAndNullAfterIt) {
        EXPECT_EQ(RawOf(Beta("history").Result(), "group"), "null");

        ExpectOk(_alpha, "edit_begin", R"({"label":"Mine"})");
        ExpectOk(_alpha, "scene_set_node", R"({"node":"Thing","layer":3})");
        ExpectOk(_alpha, "scene_set_node", R"({"node":"Thing","layer":4})");
        EXPECT_EQ(RawOf(Beta("history").Result(), "group"), Format(R"({{"author":"alpha","edits":2,"label":"Mine","owner":{}}})", _alpha->GetId()));

        ASSERT_TRUE(Alpha("edit_commit").IsOk());
        EXPECT_EQ(RawOf(Beta("history").Result(), "group"), "null");
    }

    TEST_F(SceneControlGroupTest, CommitAndRollbackWithNoGroupAreNoEdit) {
        EXPECT_EQ(Alpha("edit_commit").ErrorCode(), "no_edit");
        EXPECT_EQ(Alpha("edit_rollback").ErrorCode(), "no_edit");
        EXPECT_EQ(Alpha("edit_rollback", R"({"force":true})").ErrorCode(), "no_edit");
    }

    TEST_F(SceneControlGroupTest, AnotherClientCannotCommitOrRollBackWithoutForceAndForceTakesAnAbandonedGroupBack) {
        _history.MarkSaved();
        const String before = Snapshot();
        ExpectOk(_alpha, "edit_begin", R"({"label":"Abandoned"})");
        WriteSeveralThings(_alpha);

        EXPECT_EQ(Beta("edit_commit").ErrorCode(), "edit_open");
        EXPECT_EQ(Beta("edit_rollback").ErrorCode(), "edit_open");
        EXPECT_EQ(Beta("edit_rollback", R"({"force":false})").ErrorCode(), "edit_open");
        ASSERT_NE(_history.GetOpenGroup(), nullptr);

        const ControlReply forced = Beta("edit_rollback", R"({"force":true})");
        ASSERT_TRUE(forced.IsOk()) << forced.ErrorMessage().c_str();
        EXPECT_EQ(BoolOf(forced.Result(), "restored"), true);
        EXPECT_EQ(Snapshot(), before);
        EXPECT_EQ(_history.GetOpenGroup(), nullptr);
        EXPECT_EQ(Alpha("edit_commit").ErrorCode(), "no_edit");
        EXPECT_TRUE(Beta("scene_set_node", R"({"node":"Thing","layer":3})").IsOk());
    }

    TEST_F(SceneControlGroupTest, ABadLabelOrForceIsInvalidParamsAndOpensNothing) {
        const String tooLong = Format(R"({{"label":"{}"}})", String(SceneControlLimits::kMaxEditLabelBytes + 1, 'x'));
        const String longest = Format(R"({{"label":"{}"}})", String(SceneControlLimits::kMaxEditLabelBytes, 'x'));
        for (const StringView params : {StringView("{}"), StringView(R"({"label":""})"), StringView(R"({"label":3})"), StringView(R"({"label":null})"), StringView(R"({"label":"a\nb"})"),
                                        StringView(R"({"label":"a\u007fb"})"), StringView(StringView(tooLong))}) {
            EXPECT_EQ(Alpha("edit_begin", params).ErrorCode(), "invalid_params") << String(params).c_str();
        }
        EXPECT_EQ(_history.GetOpenGroup(), nullptr);

        EXPECT_TRUE(Alpha("edit_begin", longest).IsOk());
        for (const StringView params : {R"({"force":"yes"})", R"({"force":1})", R"({"force":null})"}) {
            EXPECT_EQ(Alpha("edit_rollback", params).ErrorCode(), "invalid_params") << String(params).c_str();
        }
        EXPECT_NE(_history.GetOpenGroup(), nullptr) << "a refused rollback closed nothing";
    }

    TEST_F(SceneControlGroupTest, WithNoSceneEveryMethodAnswersNoScene) {
        _active = nullptr;

        EXPECT_EQ(Alpha("edit_begin", R"({"label":"x"})").ErrorCode(), "no_scene");
        EXPECT_EQ(Alpha("edit_commit").ErrorCode(), "no_scene");
        EXPECT_EQ(Alpha("edit_rollback").ErrorCode(), "no_scene");
    }

    TEST_F(SceneControlGroupTest, AGroupOfAnotherSceneIsStaleItsOwnerCannotEndItAndTheNextWriteDropsItWithoutTheGateInTheWay) {
        ExpectOk(_alpha, "edit_begin", R"({"label":"Mine"})");
        ExpectOk(_alpha, "scene_set_node", R"({"node":"Thing","layer":3})");
        _active = _second;

        EXPECT_EQ(Alpha("edit_commit").ErrorCode(), "no_edit");
        EXPECT_EQ(Alpha("edit_rollback").ErrorCode(), "no_edit");
        EXPECT_NE(_history.GetOpenGroup(), nullptr) << "kept for the client to activate its scene again";
        EXPECT_EQ(RawOf(Beta("history").Result(), "group"), "null") << "the history of the active scene has none";

        ExpectOk(_beta, "scene_set_node", R"({"node":"Foreign","layer":2})");
        EXPECT_EQ(_history.GetOpenGroup(), nullptr);
        EXPECT_EQ(Alpha("edit_commit").ErrorCode(), "no_edit");
    }

    TEST_F(SceneControlGroupTest, AnEditThatIsNoControlCallJoinsTheGroupAndARollbackTakesItBack) {
        ExpectOk(_alpha, "edit_begin", R"({"label":"Mine"})");
        ASSERT_TRUE(_history.RenameNode(*_scene, Node("Cell"), "Renamed"_intern));
        EXPECT_EQ(_history.GetOpenGroup()->GetEditCount(), 1u);

        ASSERT_TRUE(Alpha("edit_rollback").IsOk());

        EXPECT_NE(FindNodeBelow(_scene->GetRootNode(), "Cell"), nullptr);
        EXPECT_EQ(FindNodeBelow(_scene->GetRootNode(), "Renamed"), nullptr);
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 0u);
    }

    TEST_F(SceneControlGroupTest, TheJournalHoldsTheThreeMethodsAndARefusedWriteWithItsCode) {
        const size_t first = _service.Activity().Size();
        ExpectOk(_alpha, "edit_begin", R"({"label":"Mine"})");
        EXPECT_EQ(Beta("scene_set_node", R"({"node":"Thing","layer":3})").ErrorCode(), "edit_open");
        ASSERT_TRUE(Alpha("edit_commit").IsOk());
        ExpectOk(_alpha, "edit_begin", R"({"label":"Again"})");
        ASSERT_TRUE(Alpha("edit_rollback").IsOk());

        ASSERT_EQ(_service.Activity().Size(), first + 5);
        const char* const methods[] = {"edit_begin", "scene_set_node", "edit_commit", "edit_begin", "edit_rollback"};
        for (size_t index = 0; index < 5; ++index) {
            EXPECT_EQ(_service.Activity().At(first + index).method, methods[index]);
        }
        EXPECT_EQ(_service.Activity().At(first + 1).error, "edit_open");
        EXPECT_TRUE(_service.Activity().At(first).error.empty());
    }

}  // namespace BECore::Tests
