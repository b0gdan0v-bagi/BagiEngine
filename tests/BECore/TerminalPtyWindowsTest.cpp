#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/Wait.h>
#include <SDL3/SDL_platform_defines.h>
#include <SDL3/SDL_stdinc.h>
#include <Widgets/Terminal/PtyProcess.h>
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

    }  // namespace

}  // namespace BECore::Tests

#endif
