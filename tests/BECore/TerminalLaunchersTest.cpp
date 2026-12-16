// What a chat window can run: the keys of `terminal.json`, which programs are there and the arguments of each.

#include <BECore/FileSystem/ProjectAgentConfig.h>
#include <BECore/Utils/ToolProcess.h>
#include <Common/Printers.h>
#include <SDL3/SDL_platform_defines.h>
#include <Widgets/McpConnect/McpTerminalEnvironment.h>
#include <Widgets/Terminal/TerminalLaunchers.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        Optional<String> FindNothing(StringView) {
            return std::nullopt;
        }

        const TerminalLauncherInfo& InfoOf(const Vector<TerminalLauncherInfo>& infos, TerminalLauncherKind kind) {
            for (const TerminalLauncherInfo& info : infos) {
                if (info.kind == kind) {
                    return info;
                }
            }
            ADD_FAILURE() << "no entry for the kind";
            return infos.front();
        }

    }  // namespace

    TEST(TerminalLaunchersTest, EachKindHasAStableKeyThatReadsBack) {
        EXPECT_EQ(GetTerminalLauncherKey(TerminalLauncherKind::Shell), "shell");
        EXPECT_EQ(GetTerminalLauncherKey(TerminalLauncherKind::Claude), "claude");
        EXPECT_EQ(GetTerminalLauncherKey(TerminalLauncherKind::OpenCode), "opencode");
        EXPECT_EQ(GetTerminalLauncherKey(TerminalLauncherKind::Gemini), "gemini");
        for (const TerminalLauncherKind kind : EnumUtils<TerminalLauncherKind>::Values()) {
            const Optional<TerminalLauncherKind> back = FindTerminalLauncherByKey(GetTerminalLauncherKey(kind));
            ASSERT_TRUE(back);
            EXPECT_EQ(*back, kind);
        }
        EXPECT_FALSE(FindTerminalLauncherByKey("Claude"));
        EXPECT_FALSE(FindTerminalLauncherByKey(""));
    }

    TEST(TerminalLaunchersTest, TheShellIsAlwaysAvailableAndAnAgentNamesItsProgramWhenMissing) {
        const Vector<TerminalLauncherInfo> infos = DescribeTerminalLaunchers(FindNothing);
        ASSERT_EQ(infos.size(), EnumUtils<TerminalLauncherKind>::Count());
        EXPECT_TRUE(InfoOf(infos, TerminalLauncherKind::Shell).available);
        EXPECT_TRUE(InfoOf(infos, TerminalLauncherKind::Shell).whyNot.empty());
        EXPECT_FALSE(InfoOf(infos, TerminalLauncherKind::Claude).available);
        EXPECT_EQ(InfoOf(infos, TerminalLauncherKind::Claude).whyNot, "claude was not found on PATH");
        EXPECT_EQ(InfoOf(infos, TerminalLauncherKind::OpenCode).whyNot, "opencode was not found on PATH");
        EXPECT_EQ(InfoOf(infos, TerminalLauncherKind::Gemini).whyNot, "gemini was not found on PATH");
    }

    TEST(TerminalLaunchersTest, TheFinderIsAskedForTheProgramOfEachAgent) {
        Vector<String> asked;
        const Vector<TerminalLauncherInfo> infos = DescribeTerminalLaunchers([&asked](StringView name) -> Optional<String> {
            asked.emplace_back(name);
            return name == "claude" ? Optional<String>(String("/usr/bin/claude")) : std::nullopt;
        });
        EXPECT_EQ(asked, (Vector<String>{String("claude"), String("opencode"), String("gemini")}));
        EXPECT_TRUE(InfoOf(infos, TerminalLauncherKind::Claude).available);
        EXPECT_FALSE(InfoOf(infos, TerminalLauncherKind::OpenCode).available);
    }

    TEST(TerminalLaunchersTest, ShellIsALoginShell) {
        EXPECT_EQ(MakeLauncherArguments(TerminalLauncherKind::Shell, "/bin/bash"), (Vector<String>{String("/bin/bash"), String("-l")}));
    }

    TEST(TerminalLaunchersTest, ClaudeGetsTheHintAndTheEditorsServerFromTheChatsVariablesAsOneArgument) {
        const String expected = Format("exec claude --append-system-prompt '{}' --mcp-config "
                                       "'{{\"mcpServers\":{{\"bagi-editor\":{{\"type\":\"http\",\"url\":\"${{BAGI_MCP_URL}}\",\"headers\":{{\"Authorization\":"
                                       "\"Bearer ${{BAGI_MCP_TOKEN}}\"}}}}}}}}' --settings '{{\"disabledMcpjsonServers\":[\"bagi-editor\"]}}'",
                                       kEditorAgentHint);

        EXPECT_EQ(MakeLauncherArguments(TerminalLauncherKind::Claude, "/bin/zsh"), (Vector<String>{String("/bin/zsh"), String("-l"), String("-i"), String("-c"), expected}));
        EXPECT_EQ(kProjectAgentServerName, "bagi-editor") << "the project's .mcp.json declares the same server, the one the settings turn off";
    }

    TEST(TerminalLaunchersTest, TheServerConfigReadsTheVariablesTheChatSets) {
        // claude expands `${NAME}` itself; the shell must not, or the token would stand on claude's command line
        const String line = MakeLauncherArguments(TerminalLauncherKind::Claude, "/bin/zsh").back();
        EXPECT_NE(line.find(Format("${{{}}}", kMcpUrlVariable)), String::npos);
        EXPECT_NE(line.find(Format("${{{}}}", kMcpTokenVariable)), String::npos);
    }

    TEST(TerminalLaunchersTest, OpenCodeAndGeminiGetTheHintAsTheirFirstPrompt) {
        EXPECT_EQ(MakeLauncherArguments(TerminalLauncherKind::OpenCode, "/bin/bash").back(), Format("exec opencode --prompt '{}'", kEditorAgentHint));
        EXPECT_EQ(MakeLauncherArguments(TerminalLauncherKind::Gemini, "/bin/bash").back(), Format("exec gemini -i '{}'", kEditorAgentHint));
        EXPECT_EQ(MakeLauncherArguments(TerminalLauncherKind::Gemini, "/bin/bash").size(), 5u) << "still one fixed argument after -c";
    }

    TEST(TerminalLaunchersTest, TheHintIsPlainAsciiWithoutASingleQuote) {
        EXPECT_FALSE(kEditorAgentHint.empty());
        EXPECT_EQ(kEditorAgentHint.find('\''), StringView::npos);
        for (const char c : kEditorAgentHint) {
            EXPECT_GE(static_cast<unsigned char>(c), 0x20);
            EXPECT_LT(static_cast<unsigned char>(c), 0x7F);
        }
        EXPECT_NE(kEditorAgentHint.find("bagi-editor"), StringView::npos);
    }

    TEST(TerminalLaunchersTest, QuoteForShellWrapsInSingleQuotesAndEscapesAnEmbeddedOne) {
        EXPECT_EQ(QuoteForShell(""), "''");
        EXPECT_EQ(QuoteForShell("plain"), "'plain'");
        EXPECT_EQ(QuoteForShell("it's"), R"('it'\''s')");
        EXPECT_EQ(QuoteForShell("'"), R"(''\''')");
    }

#if defined(SDL_PLATFORM_APPLE) || defined(SDL_PLATFORM_LINUX)

    namespace {

        /// Hands the quoted text to a real `sh` and reads back what it saw as one word
        String ThroughShell(StringView text) {
            const String script = Format("printf %s {}", QuoteForShell(text));
            const StringView argv[] = {"/bin/sh", "-c", script};
            const std::expected<ToolResult, String> result = RunTool(argv);
            EXPECT_TRUE(result);
            return result ? result->standardOutput : String();
        }

    }  // namespace

    TEST(TerminalLaunchersTest, WhatTheShellReadsIsTheTextWhateverItHolds) {
        for (const StringView text : {StringView("it's a 'test'"), StringView("a b  c"), StringView("$HOME `id` $(id) \\ \"x\" ; & | > *"), StringView("line1\nline2"),
                                      StringView(R"({"url":"${BAGI_MCP_URL}","Authorization":"Bearer ${BAGI_MCP_TOKEN}"})"), kEditorAgentHint}) {
            EXPECT_EQ(ThroughShell(text), String(text)) << String(text).c_str();
        }
    }

#endif

    TEST(TerminalLaunchersTest, AnEmptyShellPathIsTheFallback) {
        EXPECT_EQ(MakeLauncherArguments(TerminalLauncherKind::Shell, "").front(), "/bin/zsh");
        EXPECT_EQ(MakeLauncherArguments(TerminalLauncherKind::OpenCode, "").front(), "/bin/zsh");
    }

}  // namespace BECore::Tests
