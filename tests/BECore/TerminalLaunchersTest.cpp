// What a chat window can run: the keys of `terminal.json`, which programs are there and the arguments of each.

#include <BECore/FileSystem/ProjectAgentConfig.h>
#include <BECore/Utils/ToolProcess.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <SDL3/SDL_platform_defines.h>
#include <Widgets/EditorLayout/EditorHost.h>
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

    namespace {

        constexpr TerminalAgentHint kHints[] = {TerminalAgentHint::Neutral, TerminalAgentHint::Content, TerminalAgentHint::NoProject};

        /// The OpenCode start line of @p hint: the script chooses the flags when it runs
        String ExpectedOpenCodeLine(StringView hint) {
            return Format("exec /bin/sh -c 'case \"$(opencode --help </dev/null 2>&1)\" in *--standalone*) exec opencode --standalone --prompt \"$1\" ;; "
                          "*) exec opencode --prompt \"$1\" ;; esac' sh '{}'",
                          hint);
        }

        /// The Claude start line of @p hint: the server and the settings do not depend on it
        String ExpectedClaudeLine(StringView hint) {
            return Format("exec claude --append-system-prompt '{}' --mcp-config "
                          "'{{\"mcpServers\":{{\"bagi-editor\":{{\"type\":\"http\",\"url\":\"${{BAGI_MCP_URL}}\",\"headers\":{{\"Authorization\":"
                          "\"Bearer ${{BAGI_MCP_TOKEN}}\"}}}}}}}}' --settings '{{\"disabledMcpjsonServers\":[\"bagi-editor\"]}}'",
                          hint);
        }

    }  // namespace

    TEST(TerminalLaunchersTest, ShellIsALoginShell) {
        for (const TerminalAgentHint hint : kHints) {
            EXPECT_EQ(MakeLauncherArguments(TerminalLauncherKind::Shell, "/bin/bash", hint), (Vector<String>{String("/bin/bash"), String("-l")}));
        }
    }

    TEST(TerminalLaunchersTest, ClaudeGetsTheHintAndTheEditorsServerFromTheChatsVariablesAsOneArgument) {
        EXPECT_EQ(MakeLauncherArguments(TerminalLauncherKind::Claude, "/bin/zsh", TerminalAgentHint::Neutral),
                  (Vector<String>{String("/bin/zsh"), String("-l"), String("-i"), String("-c"), ExpectedClaudeLine(kEditorAgentHint)}));
        EXPECT_EQ(MakeLauncherArguments(TerminalLauncherKind::Claude, "/bin/zsh", TerminalAgentHint::Content),
                  (Vector<String>{String("/bin/zsh"), String("-l"), String("-i"), String("-c"), ExpectedClaudeLine(kEditorContentAgentHint)}));
        EXPECT_EQ(MakeLauncherArguments(TerminalLauncherKind::Claude, "/bin/zsh", TerminalAgentHint::NoProject),
                  (Vector<String>{String("/bin/zsh"), String("-l"), String("-i"), String("-c"), ExpectedClaudeLine(kEditorNoProjectAgentHint)}));
        EXPECT_EQ(kProjectAgentServerName, "bagi-editor") << "the project's .mcp.json declares the same server, the one the settings turn off";
    }

    TEST(TerminalLaunchersTest, OpenCodeAndGeminiGetTheHintAsTheirFirstPrompt) {
        EXPECT_EQ(MakeLauncherArguments(TerminalLauncherKind::OpenCode, "/bin/bash", TerminalAgentHint::Neutral).back(), ExpectedOpenCodeLine(kEditorAgentHint));
        EXPECT_EQ(MakeLauncherArguments(TerminalLauncherKind::OpenCode, "/bin/bash", TerminalAgentHint::Content).back(), ExpectedOpenCodeLine(kEditorContentAgentHint));
        EXPECT_EQ(MakeLauncherArguments(TerminalLauncherKind::OpenCode, "/bin/bash", TerminalAgentHint::NoProject).back(), ExpectedOpenCodeLine(kEditorNoProjectAgentHint));
        EXPECT_EQ(MakeLauncherArguments(TerminalLauncherKind::OpenCode, "/bin/bash", TerminalAgentHint::Content).size(), 5u);
        EXPECT_EQ(MakeLauncherArguments(TerminalLauncherKind::Gemini, "/bin/bash", TerminalAgentHint::Neutral).back(), Format("exec gemini -i '{}'", kEditorAgentHint));
        EXPECT_EQ(MakeLauncherArguments(TerminalLauncherKind::Gemini, "/bin/bash", TerminalAgentHint::Content).back(), Format("exec gemini -i '{}'", kEditorContentAgentHint));
        EXPECT_EQ(MakeLauncherArguments(TerminalLauncherKind::Gemini, "/bin/bash", TerminalAgentHint::NoProject).back(), Format("exec gemini -i '{}'", kEditorNoProjectAgentHint));
        EXPECT_EQ(MakeLauncherArguments(TerminalLauncherKind::Gemini, "/bin/bash", TerminalAgentHint::Content).size(), 5u) << "still one fixed argument after -c";
    }

    TEST(TerminalLaunchersTest, BothHintsArePlainAsciiWithoutASingleQuote) {
        for (const TerminalAgentHint hint : kHints) {
            const StringView text = GetTerminalAgentHint(hint);
            EXPECT_FALSE(text.empty());
            EXPECT_EQ(text.find('\''), StringView::npos);
            for (const char c : text) {
                EXPECT_GE(static_cast<unsigned char>(c), 0x20);
                EXPECT_LT(static_cast<unsigned char>(c), 0x7F);
            }
            EXPECT_NE(text.find("bagi-editor"), StringView::npos);
        }
        EXPECT_EQ(GetTerminalAgentHint(TerminalAgentHint::Neutral), kEditorAgentHint);
        EXPECT_EQ(GetTerminalAgentHint(TerminalAgentHint::Content), kEditorContentAgentHint);
        EXPECT_EQ(GetTerminalAgentHint(TerminalAgentHint::NoProject), kEditorNoProjectAgentHint);
    }

    TEST(TerminalLaunchersTest, TheContentHintIsReadableByTheEvalWithoutACppParser) {
        EXPECT_EQ(kEditorContentAgentHint.find('"'), StringView::npos);
        EXPECT_EQ(kEditorContentAgentHint.find('\\'), StringView::npos);
    }

    TEST(TerminalLaunchersTest, TheContentHintNamesTheServerTheToolsAndTheTwoRefusals) {
        for (const StringView hint : {kEditorContentAgentHint, kEditorNoProjectAgentHint}) {
            for (const StringView part : {StringView("bagi-editor"), StringView("guide("), StringView("by hand"), StringView("engine code")}) {
                EXPECT_NE(hint.find(part), StringView::npos) << String(part).c_str();
            }
        }
        EXPECT_EQ(kEditorAgentHint.find("by hand"), StringView::npos) << "the neutral hint says nothing about who edits what";
    }

    TEST(TerminalLaunchersTest, TheNoProjectHintIsEvalSafeNamesThePlainEditorsPageAndOwnsTheMissingMenuItems) {
        EXPECT_EQ(kEditorNoProjectAgentHint.find('"'), StringView::npos);
        EXPECT_EQ(kEditorNoProjectAgentHint.find('\\'), StringView::npos);
        EXPECT_NE(kEditorNoProjectAgentHint.find(kPlainEditorPageUrl), StringView::npos) << "the agent sends the person where the menu does";
        EXPECT_NE(kEditorNoProjectAgentHint.find("New game"), StringView::npos);
        EXPECT_EQ(kEditorContentAgentHint.find("New game"), StringView::npos);
        EXPECT_EQ(kEditorAgentHint.find("New game"), StringView::npos);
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
                                      StringView(R"({"url":"${BAGI_MCP_URL}","Authorization":"Bearer ${BAGI_MCP_TOKEN}"})"), kEditorAgentHint, kEditorContentAgentHint, kEditorNoProjectAgentHint}) {
            EXPECT_EQ(ThroughShell(text), String(text)) << String(text).c_str();
        }
    }

    TEST(TerminalLaunchersTest, OpenCodeGetsAPrivateServerOnlyWhenItsHelpListsTheFlag) {
        const TestTempFolder folder("terminal_opencode");
        for (const bool listsStandalone : {true, false}) {
            const String program = folder.Write("opencode", Format("#!/bin/sh\n"
                                                                   "if [ \"$1\" = --help ]; then echo '{}' >&2; exit 0; fi\n"
                                                                   "printf '[%s]\\n' \"$@\"\n",
                                                                   listsStandalone ? "  --standalone  run a private server" : "  --prompt  the first prompt"));
            const StringView runnable[] = {"/bin/chmod", "700", program};
            ASSERT_TRUE(RunTool(runnable));
            for (const TerminalAgentHint hint : kHints) {
                const String script = Format("PATH={}:/usr/bin:/bin; export PATH; {}", QuoteForShell(folder.PathOf(".")), MakeLauncherArguments(TerminalLauncherKind::OpenCode, "", hint).back());
                const StringView argv[] = {"/bin/sh", "-c", script};
                const std::expected<ToolResult, String> result = RunTool(argv);
                ASSERT_TRUE(result);
                EXPECT_EQ(result->standardOutput, Format("{}[--prompt]\n[{}]\n", listsStandalone ? "[--standalone]\n" : "", GetTerminalAgentHint(hint)));
                EXPECT_EQ(result->standardError, "") << "the probe shows nothing of its own";
            }
        }
    }

#endif

    TEST(TerminalLaunchersTest, AnEmptyShellPathIsTheFallback) {
        EXPECT_EQ(MakeLauncherArguments(TerminalLauncherKind::Shell, "", TerminalAgentHint::Neutral).front(), "/bin/zsh");
        EXPECT_EQ(MakeLauncherArguments(TerminalLauncherKind::OpenCode, "", TerminalAgentHint::Content).front(), "/bin/zsh");
    }

}  // namespace BECore::Tests
