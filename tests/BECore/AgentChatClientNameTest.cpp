// The two control connections of the agent chat sidecar (the bridge and the tool server) say `agentchat` in `client_hello`: what the editor's Activity
// rows, its toasts and the "changed: <client>" marks of a touched field then show of them.

#include <BECore/Control/ControlBuiltins.h>
#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlClient.h>
#include <BECore/Control/ControlService.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Widgets/AgentChat/AgentChatSession.h>
#include <Widgets/Feedback/ActivityPanelModel.h>
#include <Widgets/Feedback/ControlClientLabel.h>
#include <Widgets/Feedback/ToastFeed.h>
#include <Widgets/Feedback/ToastList.h>
#include <Widgets/Feedback/TouchHighlights.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint64_t kNode = 7;
        constexpr StringView kComponent = "SpriteRendererComponent";
        constexpr StringView kField = "spriteId";
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr StringView kHello = R"({"name":"agentchat"})";

        StringView TextOf(const ToastList& list, size_t index) {
            return StringView(list.At(index).text.data(), list.At(index).text.size());
        }

        class AgentChatClientNameTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                RegisterControlBuiltins(service);
                // What a write of the scene reports of the node it changed, as `scene_set` does
                service.RegisterHandler("scene_set", [this](ControlCall& call) {
                    service.ReportTouch(kNode, kComponent, kField);
                    call.ReplyEmpty();
                });
                session.RegisterControl(service);
                activity.SetService(service);
                toasts.Connect(service.Activity());
                touches.Connect(service.Touches());
            }

            /// A connection of the sidecar: opened, named by `client_hello` as `tools/agentchat` does
            IntrusivePtr<ControlClient> Connect() {
                IntrusivePtr<ControlClient> client = service.OpenConnectionClient();
                Post("client_hello", kHello, client);
                return client;
            }

            void Post(StringView method, StringView params, const IntrusivePtr<ControlClient>& client) {
                service.Post(MakeRequestText(++_nextId, method, params), [](const String&) {}, client);
                service.Drain();
            }

            static String LabelOf(const ControlClient* client) {
                Array<char, kControlClientLabelSize> buffer;
                return String(ControlClientLabel(client, buffer));
            }

            ControlService service;
            AgentChatSession session;
            ActivityPanelModel activity;
            ToastFeed toasts;
            TouchHighlights touches;

        private:
            int64_t _nextId = 0;
        };

    }  // namespace

    TEST_F(AgentChatClientNameTest, AWriteOfTheSidecarIsAnActivityRowNamedAgentchat) {
        const IntrusivePtr<ControlClient> tools = Connect();
        Post("scene_set", {}, tools);
        activity.Update();

        const ActivityPanelView& view = activity.GetView();
        ASSERT_FALSE(view.rows.empty());
        EXPECT_EQ(At(view.rows, 0).method, "scene_set");
        EXPECT_EQ(At(view.rows, 0).client, "agentchat");
    }

    TEST_F(AgentChatClientNameTest, TheNameAlsoCoversTheRowsBeforeItsHello) {
        const IntrusivePtr<ControlClient> client = service.OpenConnectionClient();
        service.Drain();
        Post("scene_set", {}, client);
        Post("client_hello", kHello, client);
        activity.Update();

        size_t writes = 0;
        for (const ActivityRow& row : activity.GetView().rows) {
            if (row.method == "scene_set") {
                ++writes;
                EXPECT_EQ(row.client, "agentchat");
            }
        }
        EXPECT_EQ(writes, 1U);
    }

    TEST_F(AgentChatClientNameTest, AFieldTheSidecarChangedIsMarkedWithItsName) {
        const IntrusivePtr<ControlClient> tools = Connect();
        Post("scene_set", {}, tools);
        touches.Update(0.0f);

        const ControlClient* const marked = touches.FindMark(kNode, kComponent, kField);
        ASSERT_NE(marked, nullptr);
        EXPECT_EQ(LabelOf(marked), "agentchat");
    }

    TEST_F(AgentChatClientNameTest, TheBridgeAndTheToolServerAreTwoClientsWithOneName) {
        const IntrusivePtr<ControlClient> bridge = Connect();
        const IntrusivePtr<ControlClient> tools = Connect();

        EXPECT_NE(bridge->GetId(), tools->GetId());
        EXPECT_EQ(LabelOf(bridge.Get()), "agentchat");
        EXPECT_EQ(LabelOf(tools.Get()), "agentchat");
    }

    TEST_F(AgentChatClientNameTest, ThePollsAndReportsOfTheBridgeLeaveNoActivityRow) {
        const IntrusivePtr<ControlClient> bridge = Connect();
        activity.Update();
        const size_t before = activity.GetView().rows.size();

        Post("agentchat_poll", R"({"state":"ready","backend":"fake","turn":0})", bridge);
        Post("agentchat_delta", R"({"turn":1,"text":"x"})", bridge);
        Post("agentchat_tool", R"({"turn":1,"call":"c","name":"scene_get","state":"done"})", bridge);
        Post("agentchat_done", R"({"turn":1,"status":"ok"})", bridge);
        Post("agentchat_state", {}, bridge);
        activity.Update();

        EXPECT_EQ(activity.GetView().rows.size(), before);
    }

    TEST_F(AgentChatClientNameTest, TheConnectToastOfTheSidecarIsTheGenericOneForItIsNamedOnlyAfterTheConnect) {
        const IntrusivePtr<ControlClient> bridge = service.OpenConnectionClient();
        service.Drain();
        Post("client_hello", kHello, bridge);
        toasts.Update(kFrameSeconds);

        // The connect is told before the client's hello: the toast cannot know the name, and the Activity panel and the marks are where it shows
        ASSERT_EQ(toasts.GetList().Size(), 1u);
        EXPECT_EQ(TextOf(toasts.GetList(), 0), "Control API client connected");
    }

}  // namespace BECore::Tests
