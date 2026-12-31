// The text a person pastes to connect an agent to the editor's MCP server, and the age shown beside a client's last call.

#include <BECore/FileSystem/ProjectAgentConfig.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TestText.h>
#include <Widgets/McpConnect/EditorAgents.h>
#include <Widgets/McpConnect/McpConnectSetup.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint16_t kPort = 8123;
        constexpr StringView kToken = "abc123secret";

        // A file's block as comment lines: the text of the project template with each line marked
        String Commented(StringView block) {
            String result;
            while (!block.empty()) {
                const size_t end = block.find('\n');
                const StringView line = block.substr(0, end);
                result.append(line.empty() ? "#" : "# ");
                result.append(line.data(), line.size());
                result.append("\n");
                block = end == StringView::npos ? StringView() : block.substr(end + 1);
            }
            return result;
        }

        constexpr StringView kClaudeKey = "claude";
        constexpr StringView kOpenCodeKey = "opencode";
        constexpr StringView kGeminiKey = "gemini";
        constexpr StringView kCodexKey = "codex";

    }  // namespace

    /// Over the shipped list; a null agent is the other client
    class McpConnectSetupTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            EditorAgentCatalog::DestroyInstance();
            EditorAgentCatalog::GetInstance().Refresh(Path());
        }

        void TearDown() override {
            EditorAgentCatalog::DestroyInstance();
        }

        static String Setup(StringView key, StringView token = kToken) {
            const EditorAgent* const agent = EditorAgentCatalog::GetInstance().Find(key);
            EXPECT_NE(agent, nullptr) << String(key);
            return MakeMcpConnectSetup(agent, kPort, token);
        }

        /// Every text the panel can copy
        static Vector<String> EveryText(StringView token = kToken) {
            Vector<String> texts;
            for (const EditorAgent& agent : EditorAgentCatalog::GetInstance().GetAgents()) {
                if (agent.setup) {
                    texts.push_back(MakeMcpConnectSetup(&agent, kPort, token));
                }
            }
            EXPECT_EQ(texts.size(), 4u);
            texts.push_back(MakeMcpConnectSetup(nullptr, kPort, token));
            return texts;
        }
    };

    TEST_F(McpConnectSetupTest, EveryAgentTextHoldsThePortAndTheToken) {
        for (const String& text : EveryText()) {
            EXPECT_TRUE(Contains(text, "127.0.0.1:8123/mcp")) << text;
            EXPECT_TRUE(Contains(text, kToken)) << text;
        }
    }

    TEST_F(McpConnectSetupTest, TheShippedTextsAreTheseWhole) {
        const String exports = "export BAGI_MCP_URL=http://127.0.0.1:8123/mcp\nexport BAGI_MCP_TOKEN=abc123secret\n";
        EXPECT_EQ(Setup(kClaudeKey), exports + "claude mcp add --transport http bagi-editor \"$BAGI_MCP_URL\" --header \"Authorization: Bearer $BAGI_MCP_TOKEN\"");
        EXPECT_EQ(Setup(kOpenCodeKey), exports +
                                           "\n# OpenCode 2: start it as opencode --standalone, the shared background service does not see these variables.\n"
                                           "\n# opencode.json of the project folder, without the marks (a project made by the editor has it):\n" +
                                           Commented(kOpenCodeJson));
        EXPECT_EQ(Setup(kGeminiKey), exports + "\n# .gemini/settings.json of the project folder, without the marks (a project made by the editor has it):\n" + Commented(kGeminiSettingsJson));
        EXPECT_EQ(Setup(kCodexKey), exports + "\n# Codex has no project file for this. In the shell where you ran the two export lines, also in a project folder, start it as:"
                                              "\n# codex -c mcp_servers.bagi-editor.url=http://127.0.0.1:8123/mcp -c mcp_servers.bagi-editor.bearer_token_env_var=BAGI_MCP_TOKEN\n");
    }

    TEST_F(McpConnectSetupTest, ThePastedTextRunsOnlyExportsCommentsAndClaudesOneCommand) {
        size_t commands = 0;
        for (const String& text : EveryText()) {
            size_t begin = 0;
            while (begin < text.size()) {
                size_t end = text.find('\n', begin);
                if (end == String::npos) {
                    end = text.size();
                }
                const StringView line(text.data() + begin, end - begin);
                if (line.starts_with("claude mcp add ")) {
                    ++commands;
                } else {
                    const bool inert = line.empty() || line.front() == '#' || line.starts_with("export ");
                    EXPECT_TRUE(inert) << String(line.data(), line.size());
                }
                begin = end + 1;
            }
        }
        EXPECT_EQ(commands, 1u);
    }

    TEST_F(McpConnectSetupTest, ASetupOfThePersonsListGetsTheAddressAndNeverTheToken) {
        Vector<String> problems;
        const Vector<EditorAgent> agents = ParseEditorAgents(R"(<root><agent key="mine" label="Mine" program="mine"><setup>)"
                                                             R"(<command>mine add ${url} "${token}"</command><comment>url: ${url}, ${BAGI_MCP_TOKEN}</comment>)"
                                                             R"(<command>mine check</command></setup></agent></root>)",
                                                             "list.xml", problems);
        ASSERT_TRUE(problems.empty() && agents.size() == 1u);

        EXPECT_EQ(MakeMcpConnectSetup(&agents[0], kPort, kToken), "export BAGI_MCP_URL=http://127.0.0.1:8123/mcp\n"
                                                                  "export BAGI_MCP_TOKEN=abc123secret\n"
                                                                  "mine add http://127.0.0.1:8123/mcp \"${token}\"\n"
                                                                  "\n# url: http://127.0.0.1:8123/mcp, ${BAGI_MCP_TOKEN}\n"
                                                                  "mine check");
    }

    TEST_F(McpConnectSetupTest, OtherClientGetsTheUrlTheHeaderAndTheExports) {
        const String text = MakeMcpConnectSetup(nullptr, kPort, kToken);
        EXPECT_TRUE(Contains(text, "URL: http://127.0.0.1:8123/mcp"));
        EXPECT_TRUE(Contains(text, "Authorization: Bearer abc123secret"));
        EXPECT_TRUE(Contains(text, "export BAGI_MCP_URL=http://127.0.0.1:8123/mcp\n"));
    }

    TEST_F(McpConnectSetupTest, ThePreviewHoldsThePlaceholderAndNeverAToken) {
        for (const String& preview : EveryText(kMcpConnectTokenPlaceholder)) {
            EXPECT_TRUE(Contains(preview, kMcpConnectTokenPlaceholder)) << preview;
            EXPECT_FALSE(Contains(preview, kToken)) << preview;
        }
    }

    TEST_F(McpConnectSetupTest, TheProjectNoteNamesEveryFile) {
        for (const ProjectAgentFile& file : kProjectAgentFiles) {
            EXPECT_TRUE(Contains(kMcpConnectProjectNote, file.path)) << String(file.path);
        }
    }

    TEST_F(McpConnectSetupTest, CallAgeUsesTheLargestWholeUnit) {
        EXPECT_EQ(FormatMcpCallAge(std::nullopt), "never");
        EXPECT_EQ(FormatMcpCallAge(0), "0 s ago");
        EXPECT_EQ(FormatMcpCallAge(59), "59 s ago");
        EXPECT_EQ(FormatMcpCallAge(60), "1 min ago");
        EXPECT_EQ(FormatMcpCallAge(3599), "59 min ago");
        EXPECT_EQ(FormatMcpCallAge(3600), "1 h ago");
        EXPECT_EQ(FormatMcpCallAge(86400), "1 d ago");
        EXPECT_EQ(FormatMcpCallAge(-5), "0 s ago");
    }

}  // namespace BECore::Tests
