// `agent.json` of the editor's user folder: what the chat's Start runs.

#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/AgentChat/AgentChatSettings.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    TEST(AgentChatSettingsTest, NoFileIsTheClaudeOfThePath) {
        const TestTempFolder folder("agent_chat_settings");
        const std::expected<AgentChatSettings, String> settings = LoadAgentChatSettings(Path(folder.PathOf(kAgentChatSettingsFile.data())));
        ASSERT_TRUE(settings) << settings.error().c_str();
        EXPECT_EQ(settings->agent, AgentChatAgentKind::Claude);
        EXPECT_EQ(settings->command, Vector<String>{String("claude")});
        EXPECT_FALSE(settings->maxBudgetUsd);
    }

    TEST(AgentChatSettingsTest, ReadsEveryMemberAndAllowsAnyLeftOut) {
        const std::expected<AgentChatSettings, String> all = ParseAgentChatSettings(R"({"agent":"sidecar","command":["python3","fake.py"],"model":"opus","maxBudgetUsd":0.5})");
        ASSERT_TRUE(all) << all.error().c_str();
        EXPECT_EQ(all->agent, AgentChatAgentKind::Sidecar);
        EXPECT_EQ(all->command, (Vector<String>{String("python3"), String("fake.py")}));
        EXPECT_EQ(all->model, "opus");
        EXPECT_EQ(all->maxBudgetUsd, 0.5);

        const std::expected<AgentChatSettings, String> one = ParseAgentChatSettings(R"({"command":"/opt/claude"})");
        ASSERT_TRUE(one) << one.error().c_str();
        EXPECT_EQ(one->command, Vector<String>{String("/opt/claude")});
        EXPECT_EQ(one->agent, AgentChatAgentKind::Claude);
    }

    TEST(AgentChatSettingsTest, RefusesWhatItDoesNotKnowAndNamesTheFile) {
        for (const StringView text : {R"([])", R"(not json)", R"({"agent":"gpt"})", R"({"command":[]})", R"({"command":[1]})", R"({"model":3})", R"({"maxBudgetUsd":0})"}) {
            const std::expected<AgentChatSettings, String> settings = ParseAgentChatSettings(text);
            ASSERT_FALSE(settings) << text.data();
            EXPECT_NE(settings.error().find("agent.json"), String::npos) << settings.error().c_str();
        }
    }

}  // namespace BECore::Tests
