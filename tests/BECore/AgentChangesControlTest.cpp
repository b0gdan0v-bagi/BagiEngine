// `editor_changes` and `editor_change_settle`: the list of what agents changed, read and settled by a control client.

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Format/Format.h>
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

        constexpr const char* kControlScenes = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Board"/>
    <node name="Cell"/>
  </nodes></scene>
</scenes></SceneManager>)";

        class AgentChangesControlTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                XmlDeserializer deserializer;
                ASSERT_TRUE(deserializer.LoadFromString(kControlScenes));
                _manager = New<SceneManager>();
                _manager->Deserialize(deserializer);
                _manager->Initialize();
                _scene = _manager->GetSceneByName("Main"_intern);
                ASSERT_NE(_scene, nullptr);
                _history.Bind(*_scene);
                _history.SetAuthorSource([this] { return _author; });
                _changes.Connect({&_history, [this] { return _scene; }, nullptr, &_service.FileTouches()});
                RegisterAgentChangesControl(_service, _changes);
            }

            void TearDown() override {
                UnregisterAgentChangesControl(_service);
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

            /// A file that the client `tool` reports as made
            void MakeFile(const char* path) {
                _service.RegisterHandler("touch", [this, path](ControlCall& call) {
                    _service.ReportFileTouch(path, ControlFileChange::PastUndo);
                    call.ReplyEmpty();
                });
                ControlReply reply;
                _service.Post(MakeRequestText(1, "touch"), [&reply](const String& text) { reply = ControlReply(StringView(text)); }, _tool);
                _service.Drain();
                ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
            }

            ControlReply List() {
                ControlReply reply = CallControlText(_service, 1, "editor_changes");
                EXPECT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
                return reply;
            }

            ControlReply Settle(StringView id, StringView action) {
                return CallControlText(_service, 2, "editor_change_settle", Format(R"({{"id":"{}","action":"{}"}})", id, action));
            }

            /// The item @p index of the array @p key of @p object; reads as nothing past the end
            static JsonView Item(JsonView object, StringView key, size_t index) {
                size_t at = 0;
                for (const JsonView item : MemberOf(object, key).Items()) {
                    if (at++ == index) {
                        return item;
                    }
                }
                ADD_FAILURE() << "no item " << index;
                return JsonView();
            }

            String CardId(size_t index) {
                return StringOf(Item(List().Result(), "groups", index), "id");
            }

            ControlService _service;
            IntrusivePtr<ControlClient> _tool = _service.OpenLocalClient("tool");
            IntrusivePtr<SceneManager> _manager;
            Scene* _scene = nullptr;
            SceneEditHistory _history;
            AgentChanges _changes;
            String _author;
        };

    }  // namespace

    TEST_F(AgentChangesControlTest, TheListHasTheCardsWithTheirRowsAndWhetherRevertIsPossibleAndTheFiles) {
        Layer("tool", "Board", 1);
        Layer("editor", "Board", 2);
        Layer("tool", "Cell", 3);
        MakeFile("assets/shapes/made.png");

        const ControlReply reply = List();
        EXPECT_EQ(IntOf(reply.Result(), "total"), 2);
        EXPECT_EQ(MemberOf(reply.Result(), "groups").Size(), 2u);

        const JsonView top = Item(reply.Result(), "groups", 0);
        EXPECT_EQ(StringOf(top, "author"), "tool");
        EXPECT_EQ(IntOf(top, "total"), 1);
        EXPECT_EQ(BoolOf(MemberOf(top, "revert"), "possible"), true);
        ASSERT_EQ(MemberOf(top, "rows").Size(), 1u);
        const JsonView row = Item(top, "rows", 0);
        EXPECT_EQ(StringOf(row, "node"), "Cell");
        EXPECT_EQ(StringOf(row, "field"), "layer");
        EXPECT_EQ(StringOf(row, "before"), "0");
        EXPECT_EQ(StringOf(row, "after"), "3");

        const JsonView revert = MemberOf(Item(reply.Result(), "groups", 1), "revert");
        EXPECT_EQ(BoolOf(revert, "possible"), false);
        EXPECT_FALSE(StringOf(revert, "why").empty());

        const JsonView file = Item(reply.Result(), "files", 0);
        EXPECT_EQ(StringOf(file, "path"), "assets/shapes/made.png");
        EXPECT_EQ(StringOf(file, "author"), "tool");
    }

    TEST_F(AgentChangesControlTest, AListOverTheLimitsSaysWhatItLeftOut) {
        for (size_t i = 0; i < kMaxChangeGroups + 1; ++i) {
            Layer("tool", "Board", static_cast<int32_t>(i) + 1);
            Layer("editor", "Cell", static_cast<int32_t>(i) + 1);
        }

        const ControlReply reply = List();
        EXPECT_EQ(MemberOf(reply.Result(), "groups").Size(), kMaxChangeGroups);
        EXPECT_EQ(IntOf(reply.Result(), "total"), static_cast<int64_t>(kMaxChangeGroups) + 1);
        EXPECT_EQ(BoolOf(reply.Result(), "truncated"), true);
    }

    TEST_F(AgentChangesControlTest, RevertTakesBackTheTopCardAndKeepTakesACardOffTheList) {
        Layer("tool", "Board", 1);
        Layer("editor", "Board", 2);
        Layer("tool", "Cell", 3);

        const ControlReply reverted = Settle(CardId(0), "revert");
        ASSERT_TRUE(reverted.IsOk()) << reverted.ErrorMessage().c_str();
        EXPECT_EQ(StringOf(reverted.Result(), "action"), "revert");
        EXPECT_EQ(Node("Cell").GetLayer(), 0);

        const ControlReply kept = Settle(CardId(0), "keep");
        ASSERT_TRUE(kept.IsOk()) << kept.ErrorMessage().c_str();
        EXPECT_EQ(Node("Board").GetLayer(), 2) << "a kept step stays";
        EXPECT_EQ(MemberOf(List().Result(), "groups").Size(), 0u);
    }

    TEST_F(AgentChangesControlTest, AnIdThatIsNoLongerListedSettlesNothing) {
        Layer("tool", "Board", 1);
        const String read = CardId(0);
        Layer("tool", "Board", 2);

        EXPECT_EQ(Settle(read, "revert").ErrorCode(), "unknown_change");
        EXPECT_EQ(Settle(read, "keep").ErrorCode(), "unknown_change");
        EXPECT_EQ(Settle("f99", "keep").ErrorCode(), "unknown_change");
        EXPECT_EQ(Node("Board").GetLayer(), 2);
        EXPECT_EQ(MemberOf(List().Result(), "groups").Size(), 1u);
    }

    TEST_F(AgentChangesControlTest, ARefusedRevertSaysWhyAndAnOpenGroupRefusesItAsUndo) {
        Layer("tool", "Board", 1);
        Layer("editor", "Board", 2);

        const ControlReply below = Settle(CardId(0), "revert");
        EXPECT_EQ(below.ErrorCode(), "revert_blocked");
        EXPECT_EQ(below.ErrorMessage(), String(AgentRevertBlockText(AgentRevertBlock::NewerStep)));

        _history.BeginGroup(*_scene, "Open");
        EXPECT_EQ(Settle(CardId(0), "revert").ErrorCode(), "edit_open");
        _history.EndGroup();
        EXPECT_EQ(Node("Board").GetLayer(), 2);

        MakeFile("assets/shapes/made.png");
        const String file = StringOf(Item(List().Result(), "files", 0), "id");
        EXPECT_EQ(Settle(file, "revert").ErrorCode(), "revert_blocked");
        ASSERT_TRUE(Settle(file, "keep").IsOk());
        EXPECT_EQ(MemberOf(List().Result(), "files").Size(), 0u);
    }

    TEST_F(AgentChangesControlTest, KeepWithAllKeepsWhatTheListLeftOutTooAndSaysHowMany) {
        for (size_t i = 0; i < kMaxChangeGroups + 1; ++i) {
            Layer("tool", "Board", static_cast<int32_t>(i) + 1);
            Layer("editor", "Cell", static_cast<int32_t>(i) + 1);
        }
        MakeFile("assets/shapes/made.png");

        const ControlReply kept = CallControlText(_service, 3, "editor_change_settle", R"({"action":"keep","all":true})");
        ASSERT_TRUE(kept.IsOk()) << kept.ErrorMessage().c_str();
        EXPECT_EQ(IntOf(kept.Result(), "kept"), static_cast<int64_t>(kMaxChangeGroups) + 2);
        EXPECT_EQ(IntOf(List().Result(), "total"), 0);
        EXPECT_EQ(MemberOf(List().Result(), "files").Size(), 0u);
        EXPECT_EQ(Node("Board").GetLayer(), static_cast<int32_t>(kMaxChangeGroups) + 1) << "a kept step stays";
    }

    TEST_F(AgentChangesControlTest, AllRefusesAnIdARevertAndAValueThatIsNoBoolean) {
        Layer("tool", "Board", 1);
        const String card = CardId(0);

        for (const String& params :
             {String(R"({"action":"revert","all":true})"), Format(R"({{"id":"{}","action":"keep","all":true}})", card), String(R"({"action":"keep","all":1})"), String(R"({"all":true})")}) {
            EXPECT_EQ(CallControlText(_service, 3, "editor_change_settle", params).ErrorCode(), "invalid_params") << params.c_str();
        }
        EXPECT_EQ(MemberOf(List().Result(), "groups").Size(), 1u);
    }

    TEST_F(AgentChangesControlTest, ACallThatNamesNoActionOfTheListIsInvalid) {
        Layer("tool", "Board", 1);
        const String card = CardId(0);

        EXPECT_EQ(Settle(card, "drop").ErrorCode(), "invalid_params");
        EXPECT_EQ(CallControlText(_service, 3, "editor_change_settle", R"({"action":"keep"})").ErrorCode(), "invalid_params");
        EXPECT_EQ(MemberOf(List().Result(), "groups").Size(), 1u);
    }

}  // namespace BECore::Tests
