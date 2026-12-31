// What a chat window can run: which programs are there and the arguments of each.

#include <BECore/FileSystem/ProjectAgentConfig.h>
#include <BECore/Utils/AsciiText.h>
#include <BECore/Utils/ToolProcess.h>
#include <Common/Printers.h>
#include <Common/ShippedConfig.h>
#include <Common/TempPath.h>
#include <SDL3/SDL_platform_defines.h>
#include <Widgets/EditorLayout/EditorHost.h>
#include <Widgets/McpConnect/EditorAgents.h>
#include <Widgets/Terminal/TerminalLaunchers.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr TerminalAgentHint kHints[] = {TerminalAgentHint::Neutral, TerminalAgentHint::Content, TerminalAgentHint::NoProject};

        constexpr StringView kUrl = "http://127.0.0.1:8123/mcp";

        /// The agent of @p key in the engine's list, which the expected lines of this file were written for; null for `shell`
        const EditorAgent* Shipped(StringView key) {
            static const Vector<EditorAgent> agents = [] {
                Vector<String> problems;
                Vector<EditorAgent> parsed = ParseEditorAgents(ReadShippedConfig(kEditorAgentsFileName), kEditorAgentsFileName, problems);
                EXPECT_TRUE(problems.empty());
                return parsed;
            }();
            for (const EditorAgent& agent : agents) {
                if (agent.key.ToStringView() == key) {
                    return &agent;
                }
            }
            EXPECT_EQ(key, EditorAgentKeys::shell.View()) << "no such agent in the shipped list";
            return nullptr;
        }

        Vector<String> ShellLine(StringView key, StringView shellPath, TerminalAgentHint hint) {
            return MakeLauncherArguments(Shipped(key), kUrl, shellPath, hint);
        }

        /// The OpenCode start line of @p hint: the script chooses the flags when it runs
        String ExpectedOpenCodeLine(StringView hint) {
            return Format("exec /bin/sh -c 'case \"$(opencode --help </dev/null 2>&1)\" in *--standalone*) exec opencode --standalone --prompt \"$1\" ;; "
                          "*) exec opencode --prompt \"$1\" ;; esac' sh '{}'",
                          hint);
        }

        /// The Codex start line of @p hint, the flag chosen as OpenCode's is
        String ExpectedCodexLine(StringView hint) {
            return Format("exec /bin/sh -c 'case \"$(codex --help </dev/null 2>&1)\" in *--no-daemon*) exec codex --no-daemon -c \"$1\" -c \"$2\" -c \"$3\" ;; "
                          "*) exec codex -c \"$1\" -c \"$2\" -c \"$3\" ;; esac' sh 'mcp_servers.bagi-editor.url={}' 'mcp_servers.bagi-editor.bearer_token_env_var=BAGI_MCP_TOKEN' "
                          "'developer_instructions={}'",
                          kUrl, hint);
        }

        /// The Claude start line of @p hint: the server and the settings do not depend on it
        String ExpectedClaudeLine(StringView hint) {
            return Format("exec claude --append-system-prompt '{}' --mcp-config "
                          "'{{\"mcpServers\":{{\"bagi-editor\":{{\"type\":\"http\",\"url\":\"${{BAGI_MCP_URL}}\",\"headers\":{{\"Authorization\":"
                          "\"Bearer ${{BAGI_MCP_TOKEN}}\"}}}}}}}}' --settings '{{\"disabledMcpjsonServers\":[\"bagi-editor\"]}}'",
                          hint);
        }

    }  // namespace

    namespace {

        Optional<String> FindNothing(StringView) {
            return std::nullopt;
        }

        const TerminalLauncherInfo& InfoOf(const Vector<TerminalLauncherInfo>& infos, StringView key) {
            for (const TerminalLauncherInfo& info : infos) {
                if (info.kind.ToStringView() == key) {
                    return info;
                }
            }
            ADD_FAILURE() << "no entry for the key";
            return infos.front();
        }

        Vector<EditorAgent> ShippedAgents() {
            return {*Shipped("claude"), *Shipped("opencode"), *Shipped("gemini"), *Shipped("codex")};
        }

    }  // namespace

    TEST(TerminalLaunchersTest, TheShellIsAlwaysAvailableAndAnAgentNamesItsProgramWhenMissing) {
        const Vector<TerminalLauncherInfo> infos = DescribeTerminalLaunchers(ShippedAgents(), FindNothing);
        ASSERT_EQ(infos.size(), 5u);
        EXPECT_TRUE(InfoOf(infos, "shell").available);
        EXPECT_TRUE(InfoOf(infos, "shell").whyNot.empty());
        EXPECT_FALSE(InfoOf(infos, "claude").available);
        EXPECT_EQ(InfoOf(infos, "claude").whyNot, "claude was not found on PATH");
        EXPECT_EQ(InfoOf(infos, "opencode").whyNot, "opencode was not found on PATH");
        EXPECT_EQ(InfoOf(infos, "gemini").whyNot, "gemini was not found on PATH");
        EXPECT_EQ(InfoOf(infos, "codex").whyNot, "codex was not found on PATH");
    }

    TEST(TerminalLaunchersTest, TheFinderIsAskedForTheProgramOfEachAgent) {
        Vector<String> asked;
        const Vector<TerminalLauncherInfo> infos = DescribeTerminalLaunchers(ShippedAgents(), [&asked](StringView name) -> Optional<String> {
            asked.emplace_back(name);
            return name == "claude" ? Optional<String>(String("/usr/bin/claude")) : std::nullopt;
        });
        EXPECT_EQ(asked, (Vector<String>{String("claude"), String("opencode"), String("gemini"), String("codex")}));
        EXPECT_TRUE(InfoOf(infos, "claude").available);
        EXPECT_FALSE(InfoOf(infos, "opencode").available);
    }

    TEST(TerminalLaunchersTest, ShellIsALoginShell) {
        for (const TerminalAgentHint hint : kHints) {
            EXPECT_EQ(ShellLine("shell", "/bin/bash", hint), (Vector<String>{String("/bin/bash"), String("-l")}));
        }
    }

    TEST(TerminalLaunchersTest, ClaudeGetsTheHintAndTheEditorsServerFromTheChatsVariablesAsOneArgument) {
        EXPECT_EQ(ShellLine("claude", "/bin/zsh", TerminalAgentHint::Neutral), (Vector<String>{String("/bin/zsh"), String("-l"), String("-i"), String("-c"), ExpectedClaudeLine(kEditorAgentHint)}));
        EXPECT_EQ(ShellLine("claude", "/bin/zsh", TerminalAgentHint::Content),
                  (Vector<String>{String("/bin/zsh"), String("-l"), String("-i"), String("-c"), ExpectedClaudeLine(kEditorContentAgentHint)}));
        EXPECT_EQ(ShellLine("claude", "/bin/zsh", TerminalAgentHint::NoProject),
                  (Vector<String>{String("/bin/zsh"), String("-l"), String("-i"), String("-c"), ExpectedClaudeLine(kEditorNoProjectAgentHint)}));
        EXPECT_EQ(kProjectAgentServerName, "bagi-editor") << "the project's .mcp.json declares the same server, the one the settings turn off";
    }

    TEST(TerminalLaunchersTest, OpenCodeAndGeminiGetTheHintAsTheirFirstPrompt) {
        EXPECT_EQ(ShellLine("opencode", "/bin/bash", TerminalAgentHint::Neutral).back(), ExpectedOpenCodeLine(kEditorAgentHint));
        EXPECT_EQ(ShellLine("opencode", "/bin/bash", TerminalAgentHint::Content).back(), ExpectedOpenCodeLine(kEditorContentAgentHint));
        EXPECT_EQ(ShellLine("opencode", "/bin/bash", TerminalAgentHint::NoProject).back(), ExpectedOpenCodeLine(kEditorNoProjectAgentHint));
        EXPECT_EQ(ShellLine("opencode", "/bin/bash", TerminalAgentHint::Content).size(), 5u);
        EXPECT_EQ(ShellLine("gemini", "/bin/bash", TerminalAgentHint::Neutral).back(), Format("exec gemini -i '{}'", kEditorAgentHint));
        EXPECT_EQ(ShellLine("gemini", "/bin/bash", TerminalAgentHint::Content).back(), Format("exec gemini -i '{}'", kEditorContentAgentHint));
        EXPECT_EQ(ShellLine("gemini", "/bin/bash", TerminalAgentHint::NoProject).back(), Format("exec gemini -i '{}'", kEditorNoProjectAgentHint));
        EXPECT_EQ(ShellLine("gemini", "/bin/bash", TerminalAgentHint::Content).size(), 5u) << "still one fixed argument after -c";
    }

    TEST(TerminalLaunchersTest, CodexGetsTheServerAndTheHintAsOverridesOfOneRun) {
        for (const TerminalAgentHint hint : kHints) {
            EXPECT_EQ(ShellLine("codex", "/bin/bash", hint).back(), ExpectedCodexLine(GetTerminalAgentHint(hint)));
        }
    }

    TEST(TerminalLaunchersTest, EveryHintIsPlainAsciiWithoutASingleQuote) {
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
        EXPECT_NE(kEditorNoProjectAgentHint.find("New app"), StringView::npos);
        EXPECT_EQ(kEditorContentAgentHint.find("New app"), StringView::npos);
        EXPECT_EQ(kEditorAgentHint.find("New app"), StringView::npos);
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
                const String script = Format("PATH={}:/usr/bin:/bin; export PATH; {}", QuoteForShell(folder.PathOf(".")), ShellLine("opencode", "", hint).back());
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
        EXPECT_EQ(ShellLine("shell", "", TerminalAgentHint::Neutral).front(), "/bin/zsh");
        EXPECT_EQ(ShellLine("opencode", "", TerminalAgentHint::Content).front(), "/bin/zsh");
    }

    namespace {

        constexpr StringView kProcessor = "C:\\Windows\\system32\\cmd.exe";
        /// The JSON arguments of Claude as the program gets them, and as a line of `cmd.exe` writes them
        constexpr StringView kServerJson = R"({"mcpServers":{"bagi-editor":{"type":"http","url":"${BAGI_MCP_URL}","headers":{"Authorization":"Bearer ${BAGI_MCP_TOKEN}"}}}})";
        constexpr StringView kSettingsJson = R"({"disabledMcpjsonServers":["bagi-editor"]})";
        constexpr StringView kQuotedServerJson = R"("{\"mcpServers\":{\"bagi-editor\":{\"type\":\"http\",\"url\":\"${BAGI_MCP_URL}\",\"headers\":{\"Authorization\":\"Bearer ${BAGI_MCP_TOKEN}\"}}}}")";
        constexpr StringView kQuotedSettingsJson = R"("{\"disabledMcpjsonServers\":[\"bagi-editor\"]}")";

        TerminalStartLine WindowsLine(StringView key, StringView program, TerminalAgentHint hint = TerminalAgentHint::Neutral) {
            std::expected<TerminalStartLine, String> line = MakeWindowsLauncherArguments(Shipped(key), program, kProcessor, kUrl, hint);
            EXPECT_TRUE(line.has_value()) << (line ? "" : line.error().c_str());
            return line ? std::move(*line) : TerminalStartLine{};
        }

        /// The arguments that run @p line in `cmd.exe`
        Vector<String> ThroughProcessor(StringView line) {
            return {String(kProcessor), String("/d"), String("/s"), String("/c"), Format("\"{}\"", line)};
        }

    }  // namespace

    TEST(TerminalLaunchersTest, TheWindowsShellIsPowerShellElseTheCommandProcessor) {
        const auto only = [](StringView has) { return [has](StringView name) -> Optional<String> { return name == has ? Optional<String>(Format("C:\\bin\\{}.exe", name)) : std::nullopt; }; };
        EXPECT_EQ(ChooseWindowsShell([](StringView name) -> Optional<String> { return Format("C:\\bin\\{}.exe", name); }, kProcessor), "C:\\bin\\pwsh.exe");
        EXPECT_EQ(ChooseWindowsShell(only("powershell"), kProcessor), "C:\\bin\\powershell.exe");
        const auto batchPwsh = [](StringView name) -> Optional<String> { return Format("C:\\bin\\{}{}", name, name == "pwsh" ? ".cmd" : ".exe"); };
        EXPECT_EQ(ChooseWindowsShell(batchPwsh, kProcessor), "C:\\bin\\powershell.exe");
        // Windows drops the trailing dot, so this names the batch file too
        const auto dottedPwsh = [](StringView name) -> Optional<String> { return Format("C:\\bin\\{}{}", name, name == "pwsh" ? ".cmd." : ".exe"); };
        EXPECT_EQ(ChooseWindowsShell(dottedPwsh, kProcessor), "C:\\bin\\powershell.exe");
        EXPECT_EQ(ChooseWindowsShell(FindNothing, kProcessor), String(kProcessor));
    }

    TEST(TerminalLaunchersTest, TheWindowsShellStartsItselfAndPowerShellWithoutItsBanner) {
        for (const StringView shell : {StringView("C:/Program Files/PowerShell/7/pwsh.exe"), StringView("C:\\v1.0\\PowerShell.EXE")}) {
            const TerminalStartLine line = WindowsLine("shell", shell);
            ASSERT_EQ(line.arguments.size(), 2u);
            EXPECT_EQ(line.arguments.front().find('/'), String::npos);
            EXPECT_EQ(line.arguments.back(), "-NoLogo");
            EXPECT_FALSE(line.verbatimArguments);
        }
        EXPECT_EQ(WindowsLine("shell", kProcessor).arguments, (Vector<String>{String(kProcessor)}));
    }

    TEST(TerminalLaunchersTest, AnAgentsExeIsStartedItselfWithItsFlags) {
        for (const TerminalAgentHint hint : kHints) {
            const String text(GetTerminalAgentHint(hint));
            const TerminalStartLine claude = WindowsLine("claude", "C:/Users/a b/.local/bin/claude.exe", hint);
            EXPECT_EQ(claude.arguments, (Vector<String>{String("C:\\Users\\a b\\.local\\bin\\claude.exe"), String("--append-system-prompt"), text, String("--mcp-config"), String(kServerJson),
                                                        String("--settings"), String(kSettingsJson)}));
            EXPECT_FALSE(claude.verbatimArguments);
            const TerminalStartLine gemini = WindowsLine("gemini", "C:\\npm\\gemini.exe", hint);
            EXPECT_EQ(gemini.arguments, (Vector<String>{String("C:\\npm\\gemini.exe"), String("-i"), text}));
            EXPECT_FALSE(gemini.verbatimArguments);
        }
    }

    TEST(TerminalLaunchersTest, AnAgentsBatchFileGoesThroughTheCommandProcessorWithEveryValueQuoted) {
        for (const TerminalAgentHint hint : kHints) {
            const StringView text = GetTerminalAgentHint(hint);
            const TerminalStartLine claude = WindowsLine("claude", "C:/Users/a b/npm/claude.cmd", hint);
            EXPECT_EQ(claude.arguments,
                      ThroughProcessor(Format(R"("C:\Users\a b\npm\claude.cmd" --append-system-prompt "{}" --mcp-config {} --settings {})", text, kQuotedServerJson, kQuotedSettingsJson)));
            EXPECT_TRUE(claude.verbatimArguments);
            const TerminalStartLine gemini = WindowsLine("gemini", "C:\\npm\\gemini.CMD", hint);
            EXPECT_EQ(gemini.arguments, ThroughProcessor(Format(R"("C:\npm\gemini.CMD" -i "{}")", text)));
            EXPECT_TRUE(gemini.verbatimArguments);
        }
    }

    TEST(TerminalLaunchersTest, EveryAgentOnWindowsLooksForNoProgramInTheChatsFolderAndTheShellAsThePersonSetIt) {
        const Vector<Pair<String, String>> environment = {{String("NoDefaultCurrentDirectoryInExePath"), String("1")}};
        for (const StringView program : {StringView("C:\\npm\\agent.exe"), StringView("C:\\npm\\agent.cmd")}) {
            for (const StringView key : {StringView("claude"), StringView("opencode"), StringView("gemini"), StringView("codex")}) {
                EXPECT_EQ(WindowsLine(key, program).environment, environment) << String(program).c_str();
            }
            EXPECT_TRUE(WindowsLine("shell", program).environment.empty());
        }
    }

    TEST(TerminalLaunchersTest, OpenCodesHelpIsAskedInTheSameCommandProcessorWhateverItsFileIs) {
        for (const StringView program : {StringView("C:\\a b\\opencode.exe"), StringView("C:\\a b\\opencode.cmd")}) {
            for (const TerminalAgentHint hint : kHints) {
                const StringView text = GetTerminalAgentHint(hint);
                const TerminalStartLine line = WindowsLine("opencode", program, hint);
                EXPECT_EQ(line.arguments, ThroughProcessor(Format(R"("{0}" --help <nul 2>&1 | "C:\Windows\system32\findstr.exe" /c:"--standalone" >nul)"
                                                                  R"( & if errorlevel 1 ("{0}" --prompt "{1}") else ("{0}" --standalone --prompt "{1}"))",
                                                                  program, text)));
                EXPECT_TRUE(line.verbatimArguments);
            }
        }
    }

    /// The line holds the hint twice, once per branch of the probe, so the longest hint is what could pass the limit
    TEST(TerminalLaunchersTest, CodexOnWindowsGoesThroughTheCommandProcessorWhateverItsFileIs) {
        for (const StringView program : {StringView("C:\\a b\\codex.exe"), StringView("C:\\a b\\codex.cmd")}) {
            for (const TerminalAgentHint hint : kHints) {
                const String values =
                    Format(R"(-c "mcp_servers.bagi-editor.url={}" -c "mcp_servers.bagi-editor.bearer_token_env_var=BAGI_MCP_TOKEN" -c "developer_instructions={}")", kUrl, GetTerminalAgentHint(hint));
                const TerminalStartLine line = WindowsLine("codex", program, hint);
                EXPECT_EQ(line.arguments, ThroughProcessor(Format(R"("{0}" --help <nul 2>&1 | "C:\Windows\system32\findstr.exe" /c:"--no-daemon" >nul)"
                                                                  R"( & if errorlevel 1 ("{0}" {1}) else ("{0}" --no-daemon {1}))",
                                                                  program, values)));
                EXPECT_TRUE(line.verbatimArguments);
                ASSERT_FALSE(line.arguments.empty());
                EXPECT_LT(line.arguments.back().size(), kMaxCommandProcessorLineBytes);
            }
        }
    }

    TEST(TerminalLaunchersTest, AnArgumentTheCommandProcessorWouldReadOtherwiseIsRefused) {
        for (const StringView refused : {StringView("100% sure"), StringView("!TEMP!"), StringView("two\nlines"), StringView("tab\there"), StringView(R"(one " quote)"), StringView(R"("a" & b)"),
                                         StringView(R"("a" | b)"), StringView(R"("a" < b)"), StringView(R"("a" > b)"), StringView(R"("a" ^ b)"), StringView(R"("a" (b)"), StringView(R"("a" b))")}) {
            const std::expected<String, String> quoted = QuoteForCommandProcessor(refused);
            EXPECT_FALSE(quoted.has_value()) << String(refused).c_str();
        }
        // Without a quote of its own the text stays inside the quotes of cmd.exe
        EXPECT_EQ(QuoteForCommandProcessor("a & (b) | c > d ^ e"), String(R"("a & (b) | c > d ^ e")"));
        EXPECT_EQ(QuoteForCommandProcessor(R"({"a":"b c"})"), String(R"("{\"a\":\"b c\"}")"));
        EXPECT_EQ(QuoteForCommandProcessor("C:\\ends in\\"), String(R"("C:\ends in\\")"));
    }

    TEST(TerminalLaunchersTest, AStartThatCannotGoThroughTheCommandProcessorIsAnError) {
        const auto fails = [](StringView key, StringView program) { return !MakeWindowsLauncherArguments(Shipped(key), program, kProcessor, kUrl, TerminalAgentHint::Neutral).has_value(); };
        EXPECT_TRUE(fails("claude", "C:\\%USERNAME%\\claude.cmd"));
        EXPECT_TRUE(fails("opencode", "C:\\wow!\\opencode.exe"));
        EXPECT_TRUE(fails("gemini", Format("C:\\{}\\gemini.cmd", String(kMaxCommandProcessorLineBytes, 'a'))));
        // No cmd.exe reads the path of an `.exe` that is started itself
        EXPECT_FALSE(fails("claude", "C:\\100%\\claude.exe"));
    }

    namespace {

        /// An agent of a person's file, which the pool gets as one of the list does
        EditorAgent MadeUp(StringView entry) {
            Vector<String> problems;
            Vector<EditorAgent> agents = ParseEditorAgents(Format("<root>{}</root>", entry), "made-up", problems);
            EXPECT_TRUE(problems.empty() && agents.size() == 1u);
            return agents.empty() ? EditorAgent{} : std::move(agents.front());
        }

    }  // namespace

    TEST(TerminalLaunchersTest, AMadeUpAgentGetsTheAddressAndOnlyPlainWordsStandUnquoted) {
        const EditorAgent agent = MadeUp(R"(<agent key="made-up" label="Made up" program="made.up">
                                               <arg value="run"/><arg value="--url=${url}"/><arg value="_x"/><arg value=""/><arg value="-n2"/></agent>)");
        EXPECT_EQ(MakeLauncherArguments(&agent, kUrl, "/bin/sh", TerminalAgentHint::Neutral).back(), Format("exec made.up run '--url={}' '_x' '' -n2", kUrl));
    }

    TEST(TerminalLaunchersTest, AValueOnACommandProcessorLineThatItWouldExpandIsRefused) {
        const EditorAgent agent = MadeUp(R"(<agent key="made-up" label="Made up" program="made"><arg value="%PATH%"/></agent>)");
        EXPECT_FALSE(MakeWindowsLauncherArguments(&agent, "C:\\made.cmd", kProcessor, kUrl, TerminalAgentHint::Neutral).has_value());
        EXPECT_TRUE(MakeWindowsLauncherArguments(&agent, "C:\\made.exe", kProcessor, kUrl, TerminalAgentHint::Neutral).has_value());
    }

#if defined(SDL_PLATFORM_APPLE) || defined(SDL_PLATFORM_LINUX)

    namespace {

        /// Runs the line of @p agent with a stand-in for its program that prints each argument it got, its help text holding @p help
        String ArgumentsTheProgramGot(const EditorAgent& agent, StringView help) {
            const TestTempFolder folder("terminal_agent");
            const String program = folder.Write(agent.program.c_str(), Format("#!/bin/sh\n"
                                                                              "if [ \"$1\" = --help ]; then echo '{}'; exit 0; fi\n"
                                                                              "printf '[%s]\\n' \"$@\"\n",
                                                                              help));
            const StringView runnable[] = {"/bin/chmod", "700", program};
            EXPECT_TRUE(RunTool(runnable));
            const String script = Format("PATH={}:/usr/bin:/bin; export PATH; {}", QuoteForShell(folder.PathOf(".")), MakeLauncherArguments(&agent, kUrl, "", TerminalAgentHint::Neutral).back());
            const StringView argv[] = {"/bin/sh", "-c", script};
            const std::expected<ToolResult, String> result = RunTool(argv);
            EXPECT_TRUE(result);
            return result ? result->standardOutput : String();
        }

    }  // namespace

    TEST(TerminalLaunchersTest, WhatIsNoSubstitutionReachesTheProgramAsOneArgumentAsItIsWritten) {
        const EditorAgent agent = MadeUp(R"(<agent key="made-up" label="Made up" program="made">
                                               <arg value="${token}"/><arg value="${BAGI_MCP_URL}"/><arg value="a 'b' &quot;c&quot; $(id) ; `id`"/><arg value="${url}"/></agent>)");
        EXPECT_EQ(ArgumentsTheProgramGot(agent, ""), Format("[${{token}}]\n[${{BAGI_MCP_URL}}]\n[a 'b' \"c\" $(id) ; `id`]\n[{}]\n", kUrl));
    }

    TEST(TerminalLaunchersTest, AnIfHelpArgumentLeavesTheOtherQuotedArgumentsInTheirPlaces) {
        // Eleven quoted arguments: the tenth and on are named in braces
        const EditorAgent agent = MadeUp(R"(<agent key="made-up" label="Made up" program="made">
                                               <arg value="first one"/><arg value="--fast" ifHelp="--fast"/><arg value="level two" ifHelp="--fast"/><arg value="--say"/>
                                               <arg value="a 3"/><arg value="a 4"/><arg value="a 5"/><arg value="a 6"/><arg value="a 7"/><arg value="a 8"/><arg value="a 9"/>
                                               <arg value="a 10"/><arg value="a 11"/></agent>)");
        constexpr StringView kRest = "[a 3]\n[a 4]\n[a 5]\n[a 6]\n[a 7]\n[a 8]\n[a 9]\n[a 10]\n[a 11]\n";
        EXPECT_EQ(ArgumentsTheProgramGot(agent, "  --fast  go faster"), Format("[first one]\n[--fast]\n[level two]\n[--say]\n{}", kRest));
        EXPECT_EQ(ArgumentsTheProgramGot(agent, "  --slow  go slower"), Format("[first one]\n[--say]\n{}", kRest));
    }

#endif

#if defined(SDL_PLATFORM_WINDOWS)

    TEST(TerminalLaunchersTest, AnExeInAnyFolderIsTakenBeforeABatchFile) {
        const TestTempFolder first("terminal_finder_first");
        const TestTempFolder second("terminal_finder_second");
        first.Write("agent.cmd", "@exit 0\r\n");
        second.Write("agent.exe", "not run");
        first.Write("shim.cmd", "@exit 0\r\n");
        const Vector<String> folders = {first.PathOf("."), second.PathOf(".")};
        const Optional<String> agent = FindTerminalProgramIn("agent", folders);
        ASSERT_TRUE(agent.has_value());
        EXPECT_TRUE(AsciiText::EndsWithIgnoreCase(*agent, "agent.exe")) << agent->c_str();
        const Optional<String> shim = FindTerminalProgramIn("shim", folders);
        ASSERT_TRUE(shim.has_value());
        EXPECT_TRUE(AsciiText::EndsWithIgnoreCase(*shim, "shim.cmd")) << shim->c_str();
        EXPECT_FALSE(FindTerminalProgramIn("absent", folders).has_value());
    }

#endif

}  // namespace BECore::Tests
