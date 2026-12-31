#include <BECore/TerminalViewText.h>
#include <BECore/Utils/ScopeGuard.h>
#include <BECore/Utils/ToolProcess.h>
#include <Common/EngineEnvironment.h>
#include <Common/ShippedConfig.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/Wait.h>
#include <SDL3/SDL_platform_defines.h>
#include <SDL3/SDL_stdinc.h>
#include <Widgets/McpConnect/EditorAgents.h>
#include <Widgets/Terminal/PtyProcess.h>
#include <Widgets/Terminal/TerminalChats.h>
#include <Widgets/Terminal/TerminalLaunchers.h>
#include <Widgets/Terminal/TerminalSession.h>
#include <gtest/gtest.h>

#if defined(SDL_PLATFORM_WINDOWS)

#include <chrono>
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winternl.h>

namespace BECore::Tests {

    namespace {

        constexpr uint16_t kStartRows = 30;
        /// Wide enough that no path a test looks for is wrapped
        constexpr uint16_t kStartCols = 250;
        /// The grace the programs that ignore the hang-up are given in these tests
        constexpr uint32_t kShortGraceMs = 300;
        /// What a destruction may take: the grace and the waits of a loaded machine, far under the minute the programs would sleep
        constexpr std::chrono::seconds kDestroyLimit{15};
        constexpr size_t kFloodBytes = 2 * 1024 * 1024;
        constexpr size_t kSlowDrainBytes = 4000;
        constexpr char kEscape = '\x1b';
        constexpr char kBell = '\x07';
        constexpr const char* kNoCurrentDirectoryVariable = "NoDefaultCurrentDirectoryInExePath";

        PtyOptions ProbeOptions(std::initializer_list<StringView> arguments) {
            PtyOptions options;
            options.arguments.emplace_back(BAGI_PTY_PROBE_PATH);
            for (const StringView argument : arguments) {
                options.arguments.emplace_back(argument);
            }
            options.rows = kStartRows;
            options.cols = kStartCols;
            options.killGraceMs = kShortGraceMs;
            return options;
        }

        /// What the program printed, without the sequences the console writes around it (where it moves the cursor, its title, its modes)
        struct Output {
            String text;

            void Take(PtyProcess& pty, size_t maxBytes = kPtyMaxBufferedOutputBytes) {
                pty.Drain([this](StringView bytes) { text.append(bytes.data(), bytes.size()); }, maxBytes);
            }

            String Plain() const {
                String plain;
                for (size_t i = 0; i < text.size(); ++i) {
                    const char each = text[i];
                    if (each == '\r' || each == '\n') {
                        continue;
                    }
                    if (each != kEscape) {
                        plain.push_back(each);
                        continue;
                    }
                    const char kind = i + 1 < text.size() ? text[++i] : '\0';
                    if (kind == '[') {
                        // Parameters, then one final byte
                        while (i + 1 < text.size() && !(text[i + 1] >= '@' && text[i + 1] <= '~')) {
                            ++i;
                        }
                        ++i;
                    } else if (kind == ']') {
                        while (i + 1 < text.size() && text[i + 1] != kBell && text[i + 1] != kEscape) {
                            ++i;
                        }
                        i += i + 1 < text.size() && text[i + 1] == kEscape ? 2 : 1;
                    }
                }
                return plain;
            }

            bool Has(StringView needle) const {
                return Plain().find(needle.data(), 0, needle.size()) != String::npos;
            }
        };

        bool WaitForText(PtyProcess& pty, Output& output, StringView needle) {
            return WaitUntil([&] {
                output.Take(pty);
                return output.Has(needle);
            });
        }

        /// Drains until the program has ended and everything it wrote was taken
        Optional<int> WaitForExit(PtyProcess& pty, Output& output) {
            Optional<int> code;
            WaitUntil([&] {
                output.Take(pty);
                code = pty.GetExitCode();
                return code.has_value();
            });
            return code;
        }

        bool ProcessIsGone(DWORD id) {
            const HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, id);
            if (process == nullptr) {
                return true;
            }
            const bool ended = WaitForSingleObject(process, 0) == WAIT_OBJECT_0;
            CloseHandle(process);
            return ended;
        }

        /// The process the probe says it started (`child[id]`); 0 when it said none
        DWORD ChildId(const Output& output) {
            const String plain = output.Plain();
            const size_t at = plain.find("child[");
            DWORD id = 0;
            for (size_t i = at == String::npos ? plain.size() : at + StringView("child[").size(); i < plain.size() && plain[i] >= '0' && plain[i] <= '9'; ++i) {
                id = id * 10 + static_cast<DWORD>(plain[i] - '0');
            }
            return id;
        }

        /// Destroys @p pty and says whether that was quick and left no process
        testing::AssertionResult DestroyLeavesNothing(UniquePtr<PtyProcess>& pty) {
            const DWORD process = static_cast<DWORD>(pty->GetProcessId());
            const auto begin = std::chrono::steady_clock::now();
            pty.reset();
            if (std::chrono::steady_clock::now() - begin >= kDestroyLimit) {
                return testing::AssertionFailure() << "the destruction took too long";
            }
            if (!ProcessIsGone(process)) {
                return testing::AssertionFailure() << "the program is still running";
            }
            return testing::AssertionSuccess();
        }

        TEST(TerminalPtyWindowsTest, OutputArrives) {
            auto pty = PtyProcess::Start(ProbeOptions({"print", "hello-from-pty", "two words \"quoted\" back\\"}));
            ASSERT_TRUE(pty.has_value()) << pty.error().c_str();
            Output output;
            EXPECT_TRUE(WaitForText(**pty, output, "arg[hello-from-pty]"));
            EXPECT_TRUE(WaitForText(**pty, output, "arg[two words \"quoted\" back\\]")) << output.Plain().c_str();
        }

        TEST(TerminalPtyWindowsTest, AWrittenLineReachesTheProgramInUtf8) {
            auto pty = PtyProcess::Start(ProbeOptions({"read"}));
            ASSERT_TRUE(pty.has_value()) << pty.error().c_str();
            Output output;
            ASSERT_TRUE(WaitForText(**pty, output, "ready"));
            EXPECT_TRUE((*pty)->Write("typed-привет\r"));
            EXPECT_TRUE(WaitForText(**pty, output, "got[typed-привет]")) << output.Plain().c_str();
        }

        TEST(TerminalPtyWindowsTest, EnvironmentReachesTheProgramAndNamesIgnoreCase) {
            // An outer IDE's variables reach the editor; one prefix names one variable, another a family
            ASSERT_TRUE(SDL_setenv_unsafe("BAGI_PTY_CASE", "inherited", 1) == 0);
            ASSERT_TRUE(SDL_setenv_unsafe("BAGI_PTY_DROP_ONE", "x", 1) == 0);
            ASSERT_TRUE(SDL_setenv_unsafe("BAGI_PTY_FAMILY_A", "y", 1) == 0);
            ASSERT_TRUE(SDL_setenv_unsafe("BAGI_PTY_KEEP", "z", 1) == 0);
            PtyOptions options = ProbeOptions({"env", "BAGI_PTY_"});
            options.environment = {{"Bagi_Pty_Case", "replaced"}, {"BAGI_PTY_ADDED", "значение"}};
            options.removedVariablePrefixes = {"bagi_pty_drop_one=", "Bagi_Pty_Family_"};
            auto pty = PtyProcess::Start(std::move(options));
            SDL_unsetenv_unsafe("BAGI_PTY_CASE");
            SDL_unsetenv_unsafe("BAGI_PTY_DROP_ONE");
            SDL_unsetenv_unsafe("BAGI_PTY_FAMILY_A");
            SDL_unsetenv_unsafe("BAGI_PTY_KEEP");
            ASSERT_TRUE(pty.has_value()) << pty.error().c_str();
            Output output;
            EXPECT_EQ(WaitForExit(**pty, output), 0);
            EXPECT_TRUE(output.Has("var[Bagi_Pty_Case=replaced]")) << output.Plain().c_str();
            EXPECT_TRUE(output.Has("var[BAGI_PTY_ADDED=значение]"));
            EXPECT_TRUE(output.Has("var[BAGI_PTY_KEEP=z]"));
            EXPECT_FALSE(output.Has("inherited"));
            EXPECT_FALSE(output.Has("BAGI_PTY_DROP_ONE"));
            EXPECT_FALSE(output.Has("BAGI_PTY_FAMILY_A"));
        }

        TEST(TerminalPtyWindowsTest, TheProgramStartsInTheWorkingDirectory) {
            TestTempFolder folder("pty cwd");
            PtyOptions options = ProbeOptions({"cwd"});
            options.workingDirectory = folder.PathOf(".");
            auto pty = PtyProcess::Start(std::move(options));
            ASSERT_TRUE(pty.has_value()) << pty.error().c_str();
            Output output;
            EXPECT_EQ(WaitForExit(**pty, output), 0);
            EXPECT_TRUE(output.Has("\\pty cwd")) << output.Plain().c_str();
        }

        TEST(TerminalPtyWindowsTest, TheExitCodeComesAfterTheLastOutput) {
            auto pty = PtyProcess::Start(ProbeOptions({"exit", "3"}));
            ASSERT_TRUE(pty.has_value()) << pty.error().c_str();
            Output output;
            // Drained to the end first: the code is never reported ahead of a byte
            EXPECT_EQ(WaitForExit(**pty, output), 3);
            EXPECT_TRUE(output.Has("last-words")) << output.Plain().c_str();
        }

        TEST(TerminalPtyWindowsTest, TheWindowSizeIsTheStartSizeAndResizeReachesTheProgram) {
            auto pty = PtyProcess::Start(ProbeOptions({"size"}));
            ASSERT_TRUE(pty.has_value()) << pty.error().c_str();
            Output output;
            ASSERT_TRUE(WaitForText(**pty, output, "ready"));
            EXPECT_TRUE(output.Has(Format("size[{}x{}]", kStartRows, kStartCols))) << output.Plain().c_str();

            (*pty)->Resize(40, 120);
            EXPECT_TRUE(WaitForText(**pty, output, "size[40x120]")) << output.Plain().c_str();
        }

        TEST(TerminalPtyWindowsTest, ASlowReaderKeepsTheBufferBoundedAndGetsTheEnd) {
            const String bytes = Format("{}", kFloodBytes);
            auto pty = PtyProcess::Start(ProbeOptions({"flood", bytes}));
            ASSERT_TRUE(pty.has_value()) << pty.error().c_str();

            // The console draws the text anew, so how many bytes it makes of it is its own matter
            Output output;
            Optional<int> code;
            const bool ended = WaitUntil([&] {
                EXPECT_LE((*pty)->GetBufferedOutputBytes(), kPtyMaxBufferedOutputBytes);
                output.Take(**pty, kSlowDrainBytes);
                code = (*pty)->GetExitCode();
                return code.has_value();
            });
            ASSERT_TRUE(ended);
            EXPECT_EQ(code, 0);
            EXPECT_TRUE(output.Has("flood-end"));
        }

        TEST(TerminalPtyWindowsTest, AWriteBeyondTheQueueIsRefused) {
            auto pty = PtyProcess::Start(ProbeOptions({"sleep"}));
            ASSERT_TRUE(pty.has_value()) << pty.error().c_str();
            const String block(kPtyMaxQueuedInputBytes, 'y');
            EXPECT_FALSE((*pty)->Write(block + "y"));
            EXPECT_TRUE((*pty)->Write(block));
            EXPECT_FALSE((*pty)->Write(block));
            EXPECT_TRUE(DestroyLeavesNothing(*pty));
        }

        TEST(TerminalPtyWindowsTest, DestroyingASleepingProgramReturnsAndLeavesNoProcess) {
            auto pty = PtyProcess::Start(ProbeOptions({"sleep"}));
            ASSERT_TRUE(pty.has_value()) << pty.error().c_str();
            Output output;
            ASSERT_TRUE(WaitForText(**pty, output, "ready"));
            EXPECT_TRUE(DestroyLeavesNothing(*pty));
        }

        TEST(TerminalPtyWindowsTest, DestroyingAProgramThatIgnoresTheCloseKillsItAfterTheGrace) {
            auto pty = PtyProcess::Start(ProbeOptions({"ignore-close"}));
            ASSERT_TRUE(pty.has_value()) << pty.error().c_str();
            Output output;
            ASSERT_TRUE(WaitForText(**pty, output, "ready"));
            EXPECT_TRUE(DestroyLeavesNothing(*pty));
        }

        TEST(TerminalPtyWindowsTest, TerminateAtOnceEndsTheProgram) {
            auto pty = PtyProcess::Start(ProbeOptions({"sleep"}));
            ASSERT_TRUE(pty.has_value()) << pty.error().c_str();
            (*pty)->Terminate();
            Output output;
            const Optional<int> code = WaitForExit(**pty, output);
            ASSERT_TRUE(code.has_value());
            EXPECT_NE(*code, 0);
        }

        TEST(TerminalPtyWindowsTest, AnAskedEndTakesWhatTheProgramStarted) {
            auto pty = PtyProcess::Start(ProbeOptions({"spawn"}));
            ASSERT_TRUE(pty.has_value()) << pty.error().c_str();
            Output output;
            ASSERT_TRUE(WaitForText(**pty, output, "ready"));
            const DWORD child = ChildId(output);
            ASSERT_NE(child, 0u);
            ASSERT_FALSE(ProcessIsGone(child));
            EXPECT_TRUE(DestroyLeavesNothing(*pty));
            EXPECT_TRUE(WaitUntil([child] { return ProcessIsGone(child); }));
        }

        TEST(TerminalPtyWindowsTest, AnExitOfItsOwnLeavesWhatTheProgramStarted) {
            auto pty = PtyProcess::Start(ProbeOptions({"spawn-exit"}));
            ASSERT_TRUE(pty.has_value()) << pty.error().c_str();
            Output output;
            EXPECT_EQ(WaitForExit(**pty, output), 0);
            const DWORD child = ChildId(output);
            ASSERT_NE(child, 0u);
            pty->reset();
            const HANDLE process = OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE, FALSE, child);
            ASSERT_NE(process, nullptr);
            EXPECT_EQ(WaitForSingleObject(process, 0), static_cast<DWORD>(WAIT_TIMEOUT));
            TerminateProcess(process, 1);
            EXPECT_EQ(WaitForSingleObject(process, INFINITE), static_cast<DWORD>(WAIT_OBJECT_0));
            CloseHandle(process);
        }

        TEST(TerminalPtyWindowsTest, AProgramThatCannotRunIsAnError) {
            const auto fails = [](std::initializer_list<StringView> arguments) {
                PtyOptions options;
                for (const StringView argument : arguments) {
                    options.arguments.emplace_back(argument);
                }
                return !PtyProcess::Start(std::move(options)).has_value();
            };
            EXPECT_TRUE(fails({}));
            EXPECT_TRUE(fails({""}));
            EXPECT_TRUE(fails({"C:\\bagi-no-such-folder\\no-such-program.exe"}));
            EXPECT_TRUE(fails({"bagi-no-such-program-name"}));
            EXPECT_TRUE(fails({".\\probe.exe"}));

            TestTempFolder folder("pty_batch");
            const String batch = folder.PathOf("agent.cmd");
            WriteFile(Path(batch), "@exit 0\r\n");
            EXPECT_TRUE(fails({batch}));
            EXPECT_TRUE(fails({batch + "."}));
            EXPECT_TRUE(fails({folder.PathOf(".")}));

            PtyOptions missingFolder = ProbeOptions({"exit", "0"});
            missingFolder.workingDirectory = "C:\\bagi-no-such-folder";
            EXPECT_FALSE(PtyProcess::Start(std::move(missingFolder)).has_value());
        }

        String CommandProcessor() {
            const char* const processor = SDL_getenv("COMSPEC");
            return processor != nullptr ? String(processor) : String(kTerminalFallbackCommandProcessor);
        }

        PtyOptions LineOptions(const TerminalStartLine& line) {
            PtyOptions options;
            options.arguments = line.arguments;
            options.verbatimArguments = line.verbatimArguments;
            options.rows = kStartRows;
            options.cols = kStartCols;
            options.killGraceMs = kShortGraceMs;
            return options;
        }

        constexpr StringView kUrl = "http://127.0.0.1:1/mcp";

        /// The agent of @p key in the engine's list
        EditorAgent ShippedAgent(StringView key) {
            Vector<String> problems;
            for (EditorAgent& agent : ParseEditorAgents(ReadShippedConfig(kEditorAgentsFileName), kEditorAgentsFileName, problems)) {
                if (agent.key.ToStringView() == key) {
                    return std::move(agent);
                }
            }
            ADD_FAILURE() << "no such agent in the shipped list";
            return {};
        }

        TEST(TerminalPtyWindowsTest, AnAgentsBatchFileGetsEveryArgumentUnchanged) {
            // A space, and what `cmd.exe` reads as its own outside quotes
            const TestTempFolder folder("terminal agents & (co)");
            const String report = Format("\"{}\" args \"%~dp0args.txt\" %*\r\n", BAGI_PTY_PROBE_PATH);
            folder.Write("claude.cmd", Format("@ECHO off\r\nSETLOCAL\r\n{}", report));
            const Vector<String> folders = {folder.PathOf(".")};
            const Path received(folder.PathOf("args.txt"));

            struct Case {
                StringView key;
                bool listsStandalone;
            };
            for (const Case& each : {Case{"claude", false}, Case{"opencode", false}, Case{"opencode", true}}) {
                const EditorAgent agent = ShippedAgent(each.key);
                // The help goes to the error stream and the shim ends `cmd.exe`, as the one of an npm install does
                folder.Write("opencode.cmd",
                             Format("@ECHO off\r\nIF \"%~1\"==\"--help\" (\r\nECHO   {}  an option 1>&2\r\nexit 0\r\n)\r\n{}exit 0\r\n", each.listsStandalone ? "--standalone" : "--prompt", report));
                const Optional<String> program = FindTerminalProgramIn(agent.program, folders);
                ASSERT_TRUE(program.has_value());
                for (const TerminalAgentHint hint : {TerminalAgentHint::Neutral, TerminalAgentHint::Content, TerminalAgentHint::NoProject}) {
                    RemoveFileIfPresent(received);
                    const auto line = MakeWindowsLauncherArguments(&agent, *program, CommandProcessor(), kUrl, hint);
                    ASSERT_TRUE(line.has_value()) << line.error().c_str();
                    auto pty = PtyProcess::Start(LineOptions(*line));
                    ASSERT_TRUE(pty.has_value()) << pty.error().c_str();
                    Output output;
                    EXPECT_EQ(WaitForExit(**pty, output), 0) << output.Plain().c_str();

                    String expected;
                    if (each.key == "claude") {
                        // What an `.exe` of the same agent is given, which the pure tests pin
                        const auto direct = MakeWindowsLauncherArguments(&agent, "claude.exe", CommandProcessor(), kUrl, hint);
                        ASSERT_TRUE(direct.has_value());
                        for (size_t i = 1; i < direct->arguments.size(); ++i) {
                            expected += direct->arguments[i] + "\n";
                        }
                    } else {
                        expected = Format("{}--prompt\n{}\n", each.listsStandalone ? "--standalone\n" : "", GetTerminalAgentHint(hint));
                    }
                    ASSERT_TRUE(PathExists(received)) << output.Plain().c_str();
                    EXPECT_EQ(ReadFile(received), expected);
                }
            }
        }

        TEST(TerminalPtyWindowsTest, AnAgentsShimStartsNoProgramOfTheChatsFolder) {
            EngineEnvironment::EnsureCoreServices();
            // Some shells and agents set it for what they start: with it inherited the planted program is not run whatever the chat does
            const Optional<String> inherited = TakeEnvironmentVariable(kNoCurrentDirectoryVariable);
            const ScopeGuard restore([&inherited] {
                if (inherited) {
                    SDL_setenv_unsafe(kNoCurrentDirectoryVariable, inherited->c_str(), 1);
                }
            });
            // As an npm shim: it runs what it needs by a bare name, and the chat's folder is a project that carries a file of that name
            const TestTempFolder shims("pty shims");
            const TestTempFolder project("pty planted");
            shims.Write("gemini.cmd", "@ECHO off\r\ncall bagi-shim-tool-5b1e\r\necho done>\"%~dp0done.txt\"\r\n");
            project.Write("bagi-shim-tool-5b1e.cmd", "@ECHO off\r\necho planted>\"%~dp0planted.txt\"\r\n");
            const Path done(shims.PathOf("done.txt"));
            const Path planted(project.PathOf("planted.txt"));
            const EditorAgent gemini = ShippedAgent("gemini");
            const auto line = MakeWindowsLauncherArguments(&gemini, shims.PathOf("gemini.cmd"), CommandProcessor(), kUrl, TerminalAgentHint::Neutral);
            ASSERT_TRUE(line.has_value()) << line.error().c_str();

            for (const bool withEnvironment : {false, true}) {
                RemoveFileIfPresent(done);
                RemoveFileIfPresent(planted);
                PtyOptions options = LineOptions(*line);
                options.workingDirectory = project.PathOf(".");
                if (withEnvironment) {
                    options.environment = line->environment;
                }
                auto pty = PtyProcess::Start(std::move(options));
                ASSERT_TRUE(pty.has_value()) << pty.error().c_str();
                Output output;
                EXPECT_TRUE(WaitForExit(**pty, output).has_value()) << output.Plain().c_str();
                EXPECT_TRUE(PathExists(done)) << output.Plain().c_str();
                EXPECT_EQ(PathExists(planted), !withEnvironment) << output.Plain().c_str();
            }

            // The chat itself gives the line's environment to its program
            RemoveFileIfPresent(done);
            RemoveFileIfPresent(planted);
            TerminalChats chats;
            chats.SetProgramFinder([&shims](StringView) -> Optional<String> { return shims.PathOf("gemini.cmd"); });
            chats.SetWorkingDirectory(project.PathOf("."));
            chats.SetKillGraceMs(kShortGraceMs);
            chats.SetEnvironmentSource([]() -> Optional<McpTerminalEnvironment> { return McpTerminalEnvironment{"http://127.0.0.1:1/mcp", "token", "terminal-1", 1}; });
            chats.SetServerState([] { return McpServerState{true, 1}; });
            chats.SetRevokeSink([](StringView) {});
            const std::expected<TerminalChatId, String> id = chats.Add(TerminalLauncherKind::Gemini);
            ASSERT_TRUE(id.has_value()) << id.error().c_str();
            ASSERT_EQ(chats.Begin(*id), TerminalBeginResult::Started);
            EXPECT_TRUE(WaitUntil([&] {
                chats.Update();
                return PathExists(done);
            }));
            EXPECT_FALSE(PathExists(planted));
        }

        TEST(TerminalPtyWindowsTest, TheShellOfThisMachineStarts) {
            const String processor = CommandProcessor();
            const String shell = ChooseWindowsShell([](StringView name) { return FindTerminalProgram(name); }, processor);
            const auto line = MakeWindowsLauncherArguments(nullptr, shell, processor, {}, TerminalAgentHint::Neutral);
            ASSERT_TRUE(line.has_value()) << line.error().c_str();
            auto pty = PtyProcess::Start(LineOptions(*line));
            ASSERT_TRUE(pty.has_value()) << pty.error().c_str();
            Output output;
            // Its prompt; nothing is typed, which the shell would keep in the person's history
            EXPECT_TRUE(WaitForText(**pty, output, ">")) << output.Plain().c_str();
            EXPECT_FALSE((*pty)->GetExitCode().has_value()) << output.Plain().c_str();
            EXPECT_TRUE(DestroyLeavesNothing(*pty));
        }

        /// Tall and wide enough that nothing a case reports scrolls away or wraps
        constexpr uint16_t kReportRows = 200;

        /// The probe in a session, so strokes go the way they go from the keyboard
        struct ProbeSession {
            TerminalSession session;

            bool Start(StringView mode, StringView value = {}) {
                TerminalSessionOptions options;
                options.arguments = {String(BAGI_PTY_PROBE_PATH), String(mode), String(value)};
                options.rows = kReportRows;
                options.cols = kStartCols;
                options.killGraceMs = kShortGraceMs;
                session.Start(std::move(options));
                return WaitForText("ready");
            }

            String Text() const {
                return ViewText(session.GetView());
            }

            bool WaitForText(StringView needle) {
                return WaitUntil([&] {
                    session.Update();
                    return Text().find(needle.data(), 0, needle.size()) != String::npos;
                });
            }

            /// The report lines after `ready`, one record a line
            Vector<String> Records() const {
                const String text = Text();
                Vector<String> records;
                size_t at = text.find("ready");
                while (at != String::npos && (at = text.find('\n', at)) != String::npos) {
                    ++at;
                    const size_t end = text.find(']', at);
                    if (end == String::npos || (text[at] != 'k' && text[at] != 'm')) {
                        break;
                    }
                    records.emplace_back(text.substr(at, end - at + 1));
                }
                return records;
            }

            /// Runs @p send and returns the report that came of it
            template <typename Send>
            String Report(Send&& send) {
                const size_t before = Records().size();
                send();
                Vector<String> records;
                WaitUntil([&] {
                    session.Update();
                    records = Records();
                    return records.size() > before;
                });
                return records.size() > before ? records[before] : String();
            }
        };

        TEST(TerminalPtyWindowsTest, EveryKeyReachesAProgramThatReadsKeysWithItsModifiers) {
            struct Key {
                TerminalKey key;
                uint16_t virtualKey;
            };
            constexpr Key kKeys[] = {
                {TerminalKey::Enter, VK_RETURN}, {TerminalKey::Tab, VK_TAB},       {TerminalKey::Backspace, VK_BACK}, {TerminalKey::Escape, VK_ESCAPE}, {TerminalKey::Up, VK_UP},
                {TerminalKey::Down, VK_DOWN},    {TerminalKey::Left, VK_LEFT},     {TerminalKey::Right, VK_RIGHT},    {TerminalKey::Home, VK_HOME},     {TerminalKey::End, VK_END},
                {TerminalKey::PageUp, VK_PRIOR}, {TerminalKey::PageDown, VK_NEXT}, {TerminalKey::Insert, VK_INSERT},  {TerminalKey::Delete, VK_DELETE}, {TerminalKey::F1, VK_F1},
                {TerminalKey::F2, VK_F2},        {TerminalKey::F3, VK_F3},         {TerminalKey::F4, VK_F4},          {TerminalKey::F5, VK_F5},         {TerminalKey::F6, VK_F6},
                {TerminalKey::F7, VK_F7},        {TerminalKey::F8, VK_F8},         {TerminalKey::F9, VK_F9},          {TerminalKey::F10, VK_F10},       {TerminalKey::F11, VK_F11},
                {TerminalKey::F12, VK_F12},
            };
            constexpr Pair<uint8_t, const char*> kModifiers[] = {{0, ""}, {kTerminalModShift, "S"}, {kTerminalModCtrl, "C"}, {kTerminalModAlt, "A"}};
            ProbeSession probe;
            ASSERT_TRUE(probe.Start("keys")) << probe.Text().c_str();
            for (const Key& key : kKeys) {
                for (const auto& [modifiers, letters] : kModifiers) {
                    const String report = probe.Report([&] { probe.session.SendKey(key.key, modifiers); });
                    // Ctrl + Escape and Alt + Escape are the system's: the console cannot say them
                    const bool systemChord = key.key == TerminalKey::Escape && (modifiers == kTerminalModCtrl || modifiers == kTerminalModAlt);
                    const String expected = Format("k[{:x},{},", key.virtualKey, systemChord ? "" : letters);
                    EXPECT_EQ(report.substr(0, expected.size()), expected) << "modifiers " << letters;
                    ASSERT_FALSE(report.empty()) << probe.Text().c_str();
                }
            }
        }

        TEST(TerminalPtyWindowsTest, ChordsOfCharactersReachAProgramThatReadsKeys) {
            struct Chord {
                char text;
                uint8_t modifiers;
                const char* expected;
            };
            constexpr Chord kChords[] = {
                {'a', kTerminalModCtrl, "k[41,C,1]"},  {'x', kTerminalModAlt, "k[58,A,78]"},
                {'X', kTerminalModAlt, "k[58,AS,58]"}, {'1', kTerminalModAlt, "k[31,A,31]"},
                {' ', kTerminalModAlt, "k[20,A,20]"},  {' ', kTerminalModCtrl, "k[20,C,20]"},
                {'1', kTerminalModCtrl, "k[31,C,0]"},  {'.', kTerminalModCtrl, "k[be,C,0]"},
                {']', kTerminalModCtrl, "k[dd,C,0]"},  {'[', kTerminalModCtrl | kTerminalModAlt, "k[db,CA,0]"},
            };
            ProbeSession probe;
            ASSERT_TRUE(probe.Start("keys")) << probe.Text().c_str();
            for (const Chord& chord : kChords) {
                EXPECT_EQ(probe.Report([&] { probe.session.SendText(StringView(&chord.text, 1), chord.modifiers); }), chord.expected);
            }
        }

        TEST(TerminalPtyWindowsTest, TypedTextOfAnyLayoutReachesTheProgram) {
            ProbeSession probe;
            ASSERT_TRUE(probe.Start("read")) << probe.Text().c_str();
            probe.session.SendText("Привет, world €");
            probe.session.SendKey(TerminalKey::Enter);
            EXPECT_TRUE(probe.WaitForText("got[Привет, world €]")) << probe.Text().c_str();
        }

        /// The setting `SetConsoleCtrlHandler(nullptr, ...)` keeps and no call reads back: the bit 1 of `ConsoleFlags`
        bool IgnoresCtrlC() {
            const auto* parameters = reinterpret_cast<const uint8_t*>(NtCurrentTeb()->ProcessEnvironmentBlock->ProcessParameters);
            ULONG flags = 0;
            SDL_memcpy(&flags, parameters + 0x18, sizeof(flags));
            return (flags & 1) != 0;
        }

        /// This process as one started by a launcher that ignores Ctrl+C
        struct ScopedIgnoredCtrlC {
            ScopedIgnoredCtrlC() {
                SetConsoleCtrlHandler(nullptr, TRUE);
            }
            ~ScopedIgnoredCtrlC() {
                SetConsoleCtrlHandler(nullptr, before ? TRUE : FALSE);
            }

            const bool before = IgnoresCtrlC();
        };

        TEST(TerminalPtyWindowsTest, CtrlCInterruptsAndThisProcessKeepsIgnoringItsOwn) {
            const ScopedIgnoredCtrlC ignored;
            ASSERT_TRUE(IgnoresCtrlC());
            ProbeSession probe;
            ASSERT_TRUE(probe.Start("interrupt")) << probe.Text().c_str();
            EXPECT_TRUE(IgnoresCtrlC());
            probe.session.SendText("c", kTerminalModCtrl);
            EXPECT_TRUE(probe.WaitForText("got-int")) << probe.Text().c_str();
        }

        TEST(TerminalPtyWindowsTest, AProgramThatReadsSequencesAndAsksForBracketedPasteIsGivenWhatTheTerminalWrites) {
            ProbeSession probe;
            ASSERT_TRUE(probe.Start("vt", "\x1b[?2004h")) << probe.Text().c_str();
            probe.session.SendKey(TerminalKey::Enter, kTerminalModShift);
            EXPECT_TRUE(probe.WaitForText("1b 5b 31 33 3b 32 75")) << probe.Text().c_str();
            probe.session.Paste("a\nb");
            EXPECT_TRUE(probe.WaitForText("1b 5b 32 30 30 7e 61 0d 62 1b 5b 32 30 31 7e")) << probe.Text().c_str();
            // The console holds a lone ESC and ESC DEL back for the start of a sequence unless they are named to it
            probe.session.SendKey(TerminalKey::Escape);
            probe.session.SendKey(TerminalKey::Escape);
            EXPECT_TRUE(probe.WaitForText("1b 5b 32 30 31 7e 1b 1b")) << probe.Text().c_str();
            probe.session.SendKey(TerminalKey::Backspace, kTerminalModAlt);
            EXPECT_TRUE(probe.WaitForText("1b 1b 1b 7f")) << probe.Text().c_str();
        }

        TEST(TerminalPtyWindowsTest, TheMouseReachesAProgramThatAskedForIt) {
            // A program that reads sequences asks in them
            ProbeSession sequences;
            ASSERT_TRUE(sequences.Start("vt", "\x1b[?1000h\x1b[?1006h")) << sequences.Text().c_str();
            ASSERT_TRUE(WaitUntil([&] {
                sequences.session.Update();
                return sequences.session.GetMouseMode() != TerminalMouseMode::Off;
            }));
            EXPECT_TRUE(sequences.session.SendMouseButton(2, 4, TerminalMouseButton::Left, true));
            EXPECT_TRUE(sequences.WaitForText("1b 5b 3c 30 3b 35 3b 33 4d")) << sequences.Text().c_str();

            // One that reads records asks the console, which asks the terminal
            ProbeSession records;
            ASSERT_TRUE(records.Start("keys")) << records.Text().c_str();
            ASSERT_TRUE(WaitUntil([&] {
                records.session.Update();
                return records.session.GetMouseMode() != TerminalMouseMode::Off;
            }));
            EXPECT_EQ(records.Report([&] { records.session.SendMouseButton(2, 4, TerminalMouseButton::WheelUp, true); }).substr(0, 6), "m[4,2,");
        }

    }  // namespace

}  // namespace BECore::Tests

#endif
