// The text a person pastes to connect an agent to the editor's MCP server, and the age shown beside a client's last call.

#include <BECore/FileSystem/ProjectAgentConfig.h>
#include <Common/Printers.h>
#include <RemoteControl/McpServer.h>
#include <Widgets/McpConnect/McpConnectSetup.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint16_t kPort = 8123;
        constexpr StringView kToken = "abc123secret";

        bool Contains(StringView text, StringView part) {
            return text.find(part) != StringView::npos;
        }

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

    }  // namespace

    TEST(McpConnectSetupTest, EveryAgentTextHoldsThePortAndTheToken) {
        for (const McpConnectAgent agent : EnumUtils<McpConnectAgent>::Values()) {
            const String text = MakeMcpConnectSetup(agent, kPort, kToken);
            EXPECT_TRUE(Contains(text, "127.0.0.1:8123/mcp")) << String(GetMcpConnectAgentKey(agent));
            EXPECT_TRUE(Contains(text, kToken)) << String(GetMcpConnectAgentKey(agent));
        }
    }

    TEST(McpConnectSetupTest, ClaudeCodeIsTheThreeLinesOfTheServer) {
        EXPECT_EQ(MakeMcpConnectSetup(McpConnectAgent::ClaudeCode, kPort, kToken), MakeMcpSetupText(kPort, kToken));
    }

    TEST(McpConnectSetupTest, OpenCodeAndGeminiNameTheirFileAndCarryItsBlock) {
        const String openCode = MakeMcpConnectSetup(McpConnectAgent::OpenCode, kPort, kToken);
        EXPECT_TRUE(Contains(openCode, "opencode.json"));
        EXPECT_TRUE(Contains(openCode, Commented(kOpenCodeJson)));
        EXPECT_TRUE(Contains(openCode, "export BAGI_MCP_TOKEN=abc123secret\n"));
        EXPECT_TRUE(Contains(openCode, "\n# OpenCode 2: start it as opencode --standalone,"));

        const String gemini = MakeMcpConnectSetup(McpConnectAgent::GeminiCli, kPort, kToken);
        EXPECT_TRUE(Contains(gemini, ".gemini/settings.json"));
        EXPECT_TRUE(Contains(gemini, Commented(kGeminiSettingsJson)));
        EXPECT_FALSE(Contains(gemini, "opencode"));
    }

    TEST(McpConnectSetupTest, ThePastedTextRunsOnlyExportsAndComments) {
        for (const McpConnectAgent agent : {McpConnectAgent::OpenCode, McpConnectAgent::GeminiCli, McpConnectAgent::Other}) {
            const String text = MakeMcpConnectSetup(agent, kPort, kToken);
            size_t begin = 0;
            while (begin < text.size()) {
                size_t end = text.find('\n', begin);
                if (end == String::npos) {
                    end = text.size();
                }
                const StringView line(text.data() + begin, end - begin);
                const bool ok = line.empty() || line.front() == '#' || line.substr(0, 7) == "export ";
                EXPECT_TRUE(ok) << String(GetMcpConnectAgentKey(agent)) << ": " << String(line.data(), line.size());
                begin = end + 1;
            }
        }
    }

    TEST(McpConnectSetupTest, OtherClientGetsTheUrlTheHeaderAndTheExports) {
        const String text = MakeMcpConnectSetup(McpConnectAgent::Other, kPort, kToken);
        EXPECT_TRUE(Contains(text, "URL: http://127.0.0.1:8123/mcp"));
        EXPECT_TRUE(Contains(text, "Authorization: Bearer abc123secret"));
        EXPECT_TRUE(Contains(text, "export BAGI_MCP_URL=http://127.0.0.1:8123/mcp\n"));
    }

    TEST(McpConnectSetupTest, ThePreviewHoldsThePlaceholderAndNeverAToken) {
        for (const McpConnectAgent agent : EnumUtils<McpConnectAgent>::Values()) {
            const String preview = MakeMcpConnectSetup(agent, kPort, kMcpConnectTokenPlaceholder);
            EXPECT_TRUE(Contains(preview, kMcpConnectTokenPlaceholder)) << String(GetMcpConnectAgentKey(agent));
            EXPECT_FALSE(Contains(preview, kToken)) << String(GetMcpConnectAgentKey(agent));
        }
    }

    TEST(McpConnectSetupTest, TheProjectNoteNamesEveryFile) {
        for (const ProjectAgentFile& file : kProjectAgentFiles) {
            EXPECT_TRUE(Contains(kMcpConnectProjectNote, file.path)) << String(file.path);
        }
    }

    TEST(McpConnectSetupTest, KeysRoundTripAndAnUnknownKeyIsNone) {
        for (const McpConnectAgent agent : EnumUtils<McpConnectAgent>::Values()) {
            const Optional<McpConnectAgent> back = FindMcpConnectAgentByKey(GetMcpConnectAgentKey(agent));
            ASSERT_TRUE(back);
            EXPECT_EQ(*back, agent);
            EXPECT_FALSE(GetMcpConnectAgentLabel(agent).empty());
        }
        EXPECT_FALSE(FindMcpConnectAgentByKey("Claude Code"));
        EXPECT_FALSE(FindMcpConnectAgentByKey(""));
    }

    TEST(McpConnectSetupTest, CallAgeUsesTheLargestWholeUnit) {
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
