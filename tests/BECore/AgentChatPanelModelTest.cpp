// The Agent Chat panel's model over a session and a control service of its own: the service line, the buttons' state, the commands.

#include <BECore/Control/ControlService.h>
#include <Common/AllocCheck.h>
#include <Common/ControlTestSupport.h>
#include <Common/Printers.h>
#include <Widgets/AgentChat/AgentChatPanelModel.h>
#include <Widgets/AgentChat/AgentChatSession.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr int kSteadyFrames = 10;
        constexpr StringView kReadyPoll = R"({"backend":"fake","state":"ready"})";

        class AgentChatPanelModelTest : public ::testing::Test {
        protected:
            AgentChatPanelModelTest() : session([this] { return now; }) {}

            void SetUp() override {
                model.SetServices({&session, &service});
                model.Initialize();
            }

            ControlReply Call(StringView method, StringView params = "{}") {
                return CallControlText(service, ++_nextId, method, params);
            }

            void Run(const PoolString& command) {
                model.RunCommand(command.ToStringView(), {});
            }

            /// What the asset's input does: writes the bound field of the view
            void Type(StringView text) {
                const_cast<AgentChatPanelView&>(model.GetView()).input.assign(text.data(), text.size());
            }

            const AgentChatPanelView& View() const {
                return model.GetView();
            }

            double now = 100.0;
            ControlService service;
            AgentChatSession session;
            AgentChatPanelModel model;

        private:
            int64_t _nextId = 0;
        };

    }  // namespace

    TEST_F(AgentChatPanelModelTest, TheMethodsExistBeforeAnyPanelIsOpen) {
        EXPECT_TRUE(Call("agentchat_state").IsOk());
    }

    TEST_F(AgentChatPanelModelTest, TheServiceLineFollowsThePolls) {
        EXPECT_EQ(View().serviceLine, AgentChatServiceLine::NotConnected);

        Call("agentchat_poll", kReadyPoll);
        model.Update();
        EXPECT_EQ(View().serviceLine, AgentChatServiceLine::Ready);

        Call("agentchat_poll", R"({"state":"busy"})");
        model.Update();
        EXPECT_EQ(View().serviceLine, AgentChatServiceLine::Busy);

        Call("agentchat_poll", R"({"reason":"no API key","state":"not_configured"})");
        model.Update();
        EXPECT_EQ(View().serviceLine, AgentChatServiceLine::NotConfigured);
        EXPECT_NE(View().serviceText.find("no API key"), String::npos);

        now += AgentChatSession::kServiceTimeoutSeconds + 1.0;
        model.Update();
        EXPECT_EQ(View().serviceLine, AgentChatServiceLine::NotConnected);
    }

    TEST_F(AgentChatPanelModelTest, SendTakesTheTypedTextAndEmptiesTheInput) {
        model.Update();
        EXPECT_FALSE(View().canSend);

        Type("  ");
        model.Update();
        EXPECT_FALSE(View().canSend) << "spaces are no message";

        Type("move the coin");
        model.Update();
        EXPECT_TRUE(View().canSend);

        Run(EditorCommandIds::kAgentChatSend);
        EXPECT_TRUE(View().input.empty());
        ASSERT_EQ(session.GetMessages().size(), 1u);
        EXPECT_EQ(session.GetMessages()[0].text, "move the coin");
    }

    TEST_F(AgentChatPanelModelTest, AMessageWithNoSidecarIsQueuedAndTheViewSaysSo) {
        Type("hello");
        Run(EditorCommandIds::kAgentChatSend);
        EXPECT_TRUE(View().queued);
        EXPECT_EQ(View().serviceLine, AgentChatServiceLine::NotConnected);
        EXPECT_FALSE(View().canSend);
        EXPECT_TRUE(View().canStop);

        Call("agentchat_poll", kReadyPoll);
        model.Update();
        EXPECT_FALSE(View().queued);
        EXPECT_TRUE(View().canStop);
    }

    TEST_F(AgentChatPanelModelTest, StopIsOfferedOnlyWhileATurnIsInWorkAndClearOnlyWhenItIsNot) {
        model.Update();
        EXPECT_FALSE(View().canStop);
        EXPECT_FALSE(View().canClear);

        Type("hi");
        Run(EditorCommandIds::kAgentChatSend);
        EXPECT_TRUE(View().hasMessages);
        EXPECT_FALSE(View().canClear);

        Run(EditorCommandIds::kAgentChatStop);
        EXPECT_FALSE(View().canStop);
        EXPECT_TRUE(View().canClear);

        Run(EditorCommandIds::kAgentChatClear);
        EXPECT_FALSE(View().hasMessages);
        EXPECT_TRUE(session.GetMessages().empty());
    }

    TEST_F(AgentChatPanelModelTest, TheTranscriptVersionMovesOnlyWithTheSessions) {
        model.Update();
        const uint64_t before = View().version;
        model.Update();
        EXPECT_EQ(View().version, before);

        Type("hi");
        Run(EditorCommandIds::kAgentChatSend);
        EXPECT_GT(View().version, before);
        EXPECT_EQ(View().version, session.GetVersion());
    }

    TEST_F(AgentChatPanelModelTest, UnknownCommandsAreNotTaken) {
        EXPECT_FALSE(model.RunCommand("activity.clear", {}));
    }

    TEST_F(AgentChatPanelModelTest, ASteadyFrameAllocatesNothing) {
        Call("agentchat_poll", kReadyPoll);
        Type("hi");
        Run(EditorCommandIds::kAgentChatSend);
        Call("agentchat_poll", kReadyPoll);
        model.Update();

        ExpectNoAllocations([&] {
            for (int i = 0; i < kSteadyFrames; ++i) {
                model.Update();
            }
        });
    }

}  // namespace BECore::Tests
