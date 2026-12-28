// The edit group gate under random operations: local clients and connections that open and end, edit_begin, commit, rollback, writes by anyone, batch,
// undo and redo, and a connection that ends with a request of its own still queued. The single cases are in SceneControlGroupTest.cpp; here the
// invariants hold after every step of a seeded sequence.

#include <BECore/Control/ControlBuiltins.h>
#include <BECore/Control/ControlClient.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneControlComponents.h>
#include <BECore/Scene/SceneControlGroup.h>
#include <BECore/Scene/SceneControlLists.h>
#include <BECore/Scene/SceneControlSnapshot.h>
#include <BECore/Scene/SceneControlStructure.h>
#include <BECore/Scene/SceneControlUndo.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNodeControl.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/SceneTestSupport.h>
#include <Common/SeededSequence.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint64_t kSeeds[] = {2, 11, 57, 2024, 31337};
        constexpr size_t kStepsPerSeed = 250;
        constexpr size_t kMaxConnections = 3;

        constexpr const char* kSequenceScenes = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Thing"><components><component type="TransformComponent" x="1" y="2"/></components></node>
    <node name="Hud"><components><component type="UICanvasComponent"><elements><element type="UIElement" name="Panel"/></elements></component></components></node>
    <node name="Group"><children><node name="Other"/></children></node>
  </nodes></scene>
</scenes></SceneManager>)";

        struct Write {
            StringView method;
            StringView params;  // `{}` is replaced by a number drawn for the call
        };

        constexpr Write kWrites[] = {
            {"scene_set", R"({"node":"Thing","component":"TransformComponent","path":"x","value":{}})"},
            {"scene_set_node", R"({"node":"Thing","layer":{}})"},
            {"scene_add_node", R"({"name":"Fresh"})"},
            {"scene_remove_node", R"({"node":"Fresh"})"},
            {"scene_remove_node", R"({"node":"Group/Other"})"},
            {"scene_add_component", R"({"node":"Thing","type":"TextComponent"})"},
            {"scene_remove_component", R"({"node":"Thing","type":"TextComponent"})"},
            {"scene_list_insert", R"({"node":"Hud","component":"UICanvasComponent","path":"elements","type":"UIElement"})"},
        };

        struct Tally {
            bool closedBeforeItsBeginRan = false;
            bool ownerClosed = false;
            bool forcedRollback = false;
            bool refusedWrite = false;
            bool recordedCommit = false;
        };

        struct Actor {
            IntrusivePtr<ControlClient> client;
            bool connection = false;
            bool open = true;
        };

        /// What the history and the scene are at one moment
        struct State {
            String snapshot;
            size_t count = 0;
            size_t position = 0;
        };

        class GroupRun {
        public:
            GroupRun(uint64_t seed, Tally& tally) : _seed(seed), _random(seed), _tally(tally) {
                XmlDeserializer deserializer;
                EXPECT_TRUE(deserializer.LoadFromString(kSequenceScenes));
                _manager = LoadTestScenes(deserializer);
                _manager->Initialize();
                _scene = _manager->GetSceneByName("Main"_intern);
                // Outside the authoring mode a client may only name what the pool holds
                const PoolString fresh = "Fresh"_intern;
                EXPECT_FALSE(fresh.Empty());
                const auto provider = [this] { return _scene; };
                RegisterControlBuiltins(_service);
                RegisterSceneControl(_service, provider, {}, &_history);
                RegisterSceneNodeControl(_service, provider, &_history);
                RegisterSceneSnapshotControl(_service, provider);
                RegisterSceneStructureControl(_service, provider, [] { return false; }, _history);
                RegisterSceneComponentsControl(_service, provider, _history);
                RegisterSceneListsControl(_service, provider, _history);
                RegisterSceneUndoControl(_service, provider, _history, {&_documents, &_panels, [] { return true; }});
                RegisterSceneGroupControl(_service, provider, _history);
                _observer = _service.OpenLocalClient("observer");
                _actors.push_back({_service.OpenLocalClient("alpha")});
                _actors.push_back({_service.OpenLocalClient("beta")});
            }

            ~GroupRun() {
                _history.Clear();
            }

            void Steps() {
                for (size_t step = 0; step < kStepsPerSeed && !::testing::Test::HasFailure(); ++step) {
                    Step();
                }
            }

        private:
            void Note(const String& text) {
                _trace += text;
                _trace += "; ";
            }

            void Post(const Actor& actor, StringView method, StringView params, ControlReply& reply) {
                _service.Post(MakeRequestText(1, method, params), [&reply](const String& text) { reply = ControlReply(StringView(text)); }, actor.client);
            }

            ControlReply Call(const Actor& actor, StringView method, StringView params = {}) {
                ControlReply reply;
                Post(actor, method, params, reply);
                _service.Drain();
                return reply;
            }

            State Take() {
                const ControlReply reply = Call({_observer}, "scene_snapshot");
                EXPECT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
                return {RawOf(reply.Result(), "snapshot"), _history.GetSteps().GetStepCount(), _history.GetSteps().GetPosition()};
            }

            void ExpectSame(const State& actual, const State& expected, StringView what) {
                EXPECT_TRUE(actual.snapshot == expected.snapshot) << what.data() << ": the scene differs";
                EXPECT_EQ(actual.count, expected.count) << what.data();
                EXPECT_EQ(actual.position, expected.position) << what.data();
            }

            [[nodiscard]] bool GroupOpen() const {
                return _history.GetOpenGroup() != nullptr;
            }

            [[nodiscard]] bool Owns(const Actor& actor) const {
                return GroupOpen() && _history.GetOpenGroup()->owner == actor.client->GetId();
            }

            String WriteParams(const Write& write) {
                String params(write.params);
                const size_t at = params.find(":{}");
                if (at != String::npos) {
                    params.replace(at + 1, 2, Format("{}", _random.Below(100)));
                }
                return params;
            }

            Actor* PickConnection() {
                Vector<Actor*> open;
                for (Actor& actor : _actors) {
                    if (actor.connection && actor.open) {
                        open.push_back(&actor);
                    }
                }
                return open.empty() ? nullptr : _random.Pick(open);
            }

            /// The owner of an open group is the likelier caller, so that groups get edits and ends
            Actor& PickCaller() {
                for (Actor& actor : _actors) {
                    if (Owns(actor) && _random.Chance(1, 2)) {
                        return actor;
                    }
                }
                return _random.Pick(_actors);
            }

            void Step() {
                const size_t choice = _random.Below(100);
                if (choice < 7) {
                    Open();
                } else if (choice < 16) {
                    Close();
                } else if (choice < 30) {
                    Begin();
                } else if (choice < 62) {
                    WriteOnce();
                } else if (choice < 71) {
                    Commit();
                } else if (choice < 83) {
                    Rollback();
                } else if (choice < 91) {
                    Batch();
                } else {
                    UndoRedo();
                }
                SCOPED_TRACE(Format("seed {}, steps: {}", _seed, _trace).c_str());
                for (const Actor& actor : _actors) {
                    EXPECT_FALSE(Owns(actor) && !actor.open) << "an open group of a closed connection";
                }
            }

            void Open() {
                size_t open = 0;
                for (const Actor& actor : _actors) {
                    open += actor.connection && actor.open ? 1 : 0;
                }
                if (open >= kMaxConnections) {
                    return;
                }
                Note("open");
                _actors.push_back({_service.OpenConnectionClient(), true});
                _service.Drain();
            }

            void Close() {
                Actor* const actor = PickConnection();
                if (actor == nullptr) {
                    Open();
                    return;
                }
                const bool owned = Owns(*actor);
                const bool groupOpen = GroupOpen();
                const State before = Take();
                const size_t queued = _random.Below(3);  // nothing, an edit_begin, a write
                const Write& write = _random.Pick(kWrites);
                Note(Format("close {}{}", actor->client->GetId(), queued == 0 ? "" : queued == 1 ? " with edit_begin queued" : Format(" with {} queued", write.method)));
                ControlReply reply;
                if (queued == 1) {
                    Post(*actor, "edit_begin", R"({"label":"Late"})", reply);
                } else if (queued == 2) {
                    Post(*actor, write.method, WriteParams(write), reply);
                }
                _service.CloseConnectionClient(actor->client);
                _service.Drain();
                actor->open = false;
                SCOPED_TRACE(Format("seed {}, steps: {}", _seed, _trace).c_str());

                _tally.ownerClosed |= owned;
                if (queued == 1) {
                    EXPECT_EQ(reply.ErrorCode(), "no_client");
                    _tally.closedBeforeItsBeginRan |= !groupOpen;
                }
                if (queued == 2 && groupOpen && !owned) {
                    EXPECT_EQ(reply.ErrorCode(), "edit_open");
                }
                const State after = Take();
                if (owned) {
                    EXPECT_FALSE(GroupOpen());
                    if (queued == 2) {
                        EXPECT_LE(after.position, _begin.position + 1) << "the write behind the notice is an ordinary one";
                    } else {
                        ExpectSame(after, _begin, "the group of a closed connection");
                    }
                } else if (queued != 2 || groupOpen) {
                    ExpectSame(after, before, "a close of a connection that owns no group");
                }
            }

            void Begin() {
                Actor& actor = PickCaller();
                const bool groupOpen = GroupOpen();
                const State before = Take();
                Note(Format("edit_begin by {}", actor.client->GetId()));
                const ControlReply reply = Call(actor, "edit_begin", R"({"label":"Sequence"})");
                SCOPED_TRACE(Format("seed {}, steps: {}", _seed, _trace).c_str());

                if (!actor.open) {
                    EXPECT_EQ(reply.ErrorCode(), "no_client");
                } else if (groupOpen) {
                    EXPECT_EQ(reply.ErrorCode(), "edit_open");
                } else {
                    ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
                    EXPECT_TRUE(Owns(actor));
                    _begin = before;
                }
                ExpectSame(Take(), before, "edit_begin");
            }

            void WriteOnce() {
                Actor& actor = PickCaller();
                const Write& write = _random.Pick(kWrites);
                const String params = WriteParams(write);
                const bool refused = GroupOpen() && !Owns(actor);
                const State before = Take();
                Note(Format("{} by {}", write.method, actor.client->GetId()));
                const ControlReply reply = Call(actor, write.method, params);
                SCOPED_TRACE(Format("seed {}, steps: {}", _seed, _trace).c_str());

                if (refused) {
                    _tally.refusedWrite = true;
                    EXPECT_EQ(reply.ErrorCode(), "edit_open");
                    ExpectSame(Take(), before, "a write of another client than the owner");
                } else {
                    EXPECT_NE(reply.ErrorCode(), "edit_open") << reply.ErrorMessage().c_str();
                }
            }

            void Commit() {
                Actor& actor = PickCaller();
                const bool groupOpen = GroupOpen();
                const bool owner = Owns(actor);
                const State before = Take();
                Note(Format("edit_commit by {}", actor.client->GetId()));
                const ControlReply reply = Call(actor, "edit_commit");
                SCOPED_TRACE(Format("seed {}, steps: {}", _seed, _trace).c_str());

                if (!groupOpen || !owner) {
                    EXPECT_EQ(reply.ErrorCode(), groupOpen ? "edit_open" : "no_edit");
                    ExpectSame(Take(), before, "a commit that is refused");
                    return;
                }
                ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
                EXPECT_FALSE(GroupOpen());
                const bool recorded = BoolOf(reply.Result(), "recorded").value_or(false);
                _tally.recordedCommit |= recorded;
                const State after = Take();
                EXPECT_TRUE(after.snapshot == before.snapshot) << "a commit changes no object";
                EXPECT_EQ(after.position, _begin.position + (recorded ? 1 : 0));
                EXPECT_EQ(after.count, recorded ? after.position : _begin.count);
            }

            void Rollback() {
                Actor& actor = PickCaller();
                const bool force = _random.Chance(1, 3);
                const bool groupOpen = GroupOpen();
                const bool owner = Owns(actor);
                const State before = Take();
                Note(Format("edit_rollback by {}{}", actor.client->GetId(), force ? " forced" : ""));
                const ControlReply reply = Call(actor, "edit_rollback", force ? StringView(R"({"force":true})") : StringView());
                SCOPED_TRACE(Format("seed {}, steps: {}", _seed, _trace).c_str());

                if (!groupOpen || (!owner && !force)) {
                    EXPECT_EQ(reply.ErrorCode(), groupOpen ? "edit_open" : "no_edit");
                    ExpectSame(Take(), before, "a rollback that is refused");
                    return;
                }
                ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
                EXPECT_EQ(BoolOf(reply.Result(), "dropped"), false) << "a command of the group no longer fits";
                EXPECT_FALSE(GroupOpen());
                _tally.forcedRollback |= !owner;
                ExpectSame(Take(), _begin, "a rollback");
            }

            /// Writes in one request; with no group open the request may open one and take it back
            void Batch() {
                Actor& actor = PickCaller();
                const bool wrapped = !GroupOpen() && actor.open && _random.Chance(1, 2);
                const bool refused = GroupOpen() && !Owns(actor);
                const State before = Take();
                String calls;
                if (wrapped) {
                    calls += R"({"method":"edit_begin","params":{"label":"Batch"}},)";
                }
                const size_t writes = 1 + _random.Below(3);
                for (size_t i = 0; i < writes; ++i) {
                    const Write& write = _random.Pick(kWrites);
                    calls += Format(R"({{"method":"{}","params":{}}},)", write.method, WriteParams(write));
                }
                calls += wrapped ? R"({"method":"edit_rollback"})" : R"({"method":"ping"})";
                Note(Format("batch of {}{} by {}", writes, wrapped ? " in a group taken back" : "", actor.client->GetId()));
                const ControlReply reply = Call(actor, "batch", Format(R"({{"continueOnError":true,"calls":[{}]}})", calls));
                SCOPED_TRACE(Format("seed {}, steps: {}", _seed, _trace).c_str());

                ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
                if (wrapped) {
                    EXPECT_FALSE(GroupOpen());
                    ExpectSame(Take(), before, "a batch that rolled its own group back");
                } else if (refused) {
                    ExpectSame(Take(), before, "a batch of another client than the owner");
                }
            }

            void UndoRedo() {
                Actor& actor = PickCaller();
                const StringView method = _random.Chance(1, 2) ? "undo" : "redo";
                const bool groupOpen = GroupOpen();
                const State before = Take();
                Note(Format("{} by {}", method, actor.client->GetId()));
                const ControlReply reply = Call(actor, method);
                SCOPED_TRACE(Format("seed {}, steps: {}", _seed, _trace).c_str());

                if (groupOpen) {
                    EXPECT_EQ(reply.ErrorCode(), "edit_open");
                    ExpectSame(Take(), before, "an undo or redo while a group is open");
                } else {
                    EXPECT_NE(reply.ErrorCode(), "edit_open") << reply.ErrorMessage().c_str();
                }
            }

            uint64_t _seed = 0;
            SeededSequence _random;
            Tally& _tally;
            String _trace;
            ControlService _service;
            IntrusivePtr<SceneManager> _manager;
            Scene* _scene = nullptr;
            SceneEditHistory _history;
            ContentDocuments _documents;
            EditorDocuments _panels;
            IntrusivePtr<ControlClient> _observer;
            Vector<Actor> _actors;
            State _begin;  // at the edit_begin of the open group
        };

        class SceneControlGroupSequenceTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }
        };

    }  // namespace

    TEST_F(SceneControlGroupSequenceTest, TheGateHoldsItsInvariantsOverRandomOperations) {
        Tally tally;
        for (const uint64_t seed : kSeeds) {
            SCOPED_TRACE(Format("seed {}", seed).c_str());
            GroupRun(seed, tally).Steps();
        }

        EXPECT_TRUE(tally.closedBeforeItsBeginRan);
        EXPECT_TRUE(tally.ownerClosed);
        EXPECT_TRUE(tally.forcedRollback);
        EXPECT_TRUE(tally.refusedWrite);
        EXPECT_TRUE(tally.recordedCommit);
    }

}  // namespace BECore::Tests
