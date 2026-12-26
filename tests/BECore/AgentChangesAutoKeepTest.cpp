// The person's preference to keep what agents change without asking: what is kept as it appears, what waits, and the list of what was kept.

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Widgets/Feedback/AgentChanges.h>
#include <Widgets/Feedback/AgentChangesControl.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kKeptScenes = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Board"/>
  </nodes></scene>
</scenes></SceneManager>)";

        class AgentChangesAutoKeepTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                XmlDeserializer deserializer;
                ASSERT_TRUE(deserializer.LoadFromString(kKeptScenes));
                _manager = New<SceneManager>();
                _manager->Deserialize(deserializer);
                _manager->Initialize();
                _scene = _manager->GetSceneByName("Main"_intern);
                ASSERT_NE(_scene, nullptr);
                _history.Bind(*_scene);
                _history.SetAuthorSource([this] { return _author; });
                _changes.Connect({&_history, [this] { return _scene; }, nullptr, &_service.FileTouches(), {}, [this] { return _autoKeep; }, [this](bool on) { _autoKeep = on; }});
                RegisterAgentChangesControl(_service, _changes);
            }

            void TearDown() override {
                UnregisterAgentChangesControl(_service);
                _changes.Reset();
                _manager.Reset();
            }

            SceneNode& Board() {
                return Require(FindNodeBelow(_scene->GetRootNode(), "Board"));
            }

            /// One step that sets the layer of the node, made by @p author
            void Layer(StringView author, int32_t layer) {
                _author = String(author);
                ASSERT_TRUE(_history.SetNodeLayer(*_scene, Board(), layer));
            }

            /// A file the client `tool` reports
            void Touch(const char* path, ControlFileChange change) {
                _service.RegisterHandler("touch", [this, path, change](ControlCall& call) {
                    _service.ReportFileTouch(path, change);
                    call.ReplyEmpty();
                });
                ControlReply reply;
                _service.Post(MakeRequestText(1, "touch"), [&reply](const String& text) { reply = ControlReply(StringView(text)); }, _tool);
                _service.Drain();
                ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
            }

            static JsonView First(JsonView object, StringView key) {
                for (const JsonView item : MemberOf(object, key).Items()) {
                    return item;
                }
                ADD_FAILURE() << "an empty list";
                return JsonView();
            }

            ControlService _service;
            IntrusivePtr<ControlClient> _tool = _service.OpenLocalClient("tool");
            IntrusivePtr<SceneManager> _manager;
            Scene* _scene = nullptr;
            SceneEditHistory _history;
            AgentChanges _changes;
            String _author;
            bool _autoKeep = true;
        };

        TEST_F(AgentChangesAutoKeepTest, CardsAndFilesAreKeptAsTheyAppearAndListedAsKept) {
            Layer("tool", 1);
            Touch("assets/made.png", ControlFileChange::PastUndo);
            Touch("assets/scripts/a.luau", ControlFileChange::Edited);

            const ControlReply reply = CallControlText(_service, 2, "editor_changes");

            EXPECT_FALSE(_changes.HasPending());
            EXPECT_EQ(_changes.CountChangedFiles(), 0u) << "the touches are settled";
            EXPECT_EQ(BoolOf(reply.Result(), "autoKeep"), true);
            const JsonView card = First(reply.Result(), "groups");
            EXPECT_EQ(BoolOf(card, "kept"), true);
            EXPECT_EQ(BoolOf(MemberOf(card, "revert"), "possible"), false);
            EXPECT_EQ(MemberOf(reply.Result(), "files").Size(), 2u);
            EXPECT_EQ(BoolOf(First(reply.Result(), "files"), "kept"), true);
            EXPECT_EQ(Board().GetLayer(), 1);
        }

        TEST_F(AgentChangesAutoKeepTest, ThePersonsEditsAndTheChangesMadeWithThePreferenceOffAreNotListed) {
            _autoKeep = false;
            Layer("tool", 1);
            _changes.Update();
            EXPECT_TRUE(_changes.HasPending());

            _changes.SetAutoKeep(true);
            _changes.Update();
            EXPECT_EQ(_changes.GetKeptGroups().size(), 1u) << "what waited is kept when the preference goes on";

            Layer("editor", 2);
            _changes.Update();
            EXPECT_EQ(_changes.GetKeptGroups().size(), 1u);
        }

        TEST_F(AgentChangesAutoKeepTest, AnOpenEditGroupAndAPlayMakeItWait) {
            _author = "tool";
            _history.BeginGroup(*_scene, "Open");
            Layer("tool", 1);
            Touch("assets/made.png", ControlFileChange::PastUndo);
            _changes.Update();
            EXPECT_EQ(_changes.GetFiles().size(), 1u);
            _history.EndGroup();
            _changes.Update();
            EXPECT_FALSE(_changes.HasPending());

            _history.OpenTrial();
            Layer("tool", 2);
            _changes.Update();
            EXPECT_EQ(_changes.GetGroups().size(), 1u);
            EXPECT_EQ(_changes.GetKeptGroups().size(), 1u) << "the card of before stays listed through the Play";
            _history.DropTrial();
            _changes.Update();
            EXPECT_EQ(_changes.GetKeptGroups().size(), 1u);
        }

        TEST_F(AgentChangesAutoKeepTest, AKeptCardGoesWithItsStepsAndTheListIsClearedByThePerson) {
            Layer("tool", 1);
            Touch("assets/made.png", ControlFileChange::PastUndo);
            _changes.Update();
            ASSERT_EQ(_changes.GetKeptGroups().size(), 1u);

            _history.Undo(*_scene);
            _changes.Update();
            EXPECT_EQ(_changes.GetKeptGroups().size(), 1u) << "a redo still brings it back";

            Layer("editor", 3);
            _changes.Update();
            EXPECT_TRUE(_changes.GetKeptGroups().empty()) << "the new step dropped what was to redo";
            EXPECT_EQ(_changes.GetKeptFiles().size(), 1u);
            EXPECT_TRUE(_changes.HasRows());

            _changes.ClearKept();
            EXPECT_FALSE(_changes.HasRows());
        }

    }  // namespace

}  // namespace BECore::Tests
