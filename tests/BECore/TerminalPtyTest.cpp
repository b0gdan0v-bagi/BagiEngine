#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/Wait.h>
#include <SDL3/SDL_platform_defines.h>
#include <SDL3/SDL_stdinc.h>
#include <Widgets/Terminal/PtyProcess.h>
#include <chrono>
#include <gtest/gtest.h>
#if defined(SDL_PLATFORM_APPLE) || defined(SDL_PLATFORM_LINUX)
#include <cerrno>
#include <csignal>
#endif

namespace BECore::Tests {

    namespace {

        constexpr StringView kShell = "/bin/sh";
        constexpr uint16_t kStartRows = 30;
        constexpr uint16_t kStartCols = 100;
        /// The grace the programs that ignore a hang-up are given in these tests
        constexpr uint32_t kShortGraceMs = 300;
        /// For a program that must end by the hang-up: the kill that follows the grace must not overtake a child a loaded machine runs late
        constexpr uint32_t kHangUpGraceMs = 10'000;
        /// What a destruction may take: the grace and the waits of a loaded machine, far under the minute the programs would sleep
        constexpr std::chrono::seconds kDestroyLimit{15};

        constexpr size_t kFloodBytes = 2 * 1024 * 1024;
        constexpr size_t kSlowDrainBytes = 4000;
        constexpr size_t kBigWriteLineBytes = 64;
        constexpr size_t kBigWriteBytes = 1024 * 1024;
        constexpr size_t kStreamBlockBytes = 256 * 1024;
        constexpr size_t kStreamBytes = 3 * kPtyMaxQueuedInputBytes;
        /// A prime, so a piece of the stream that is lost, repeated or moved does not line up with the pieces it is written in
        constexpr size_t kStreamPeriod = 23;

        PtyOptions ShellOptions(StringView script) {
            PtyOptions options;
            options.arguments = {String(kShell), "-c", String(script)};
            options.rows = kStartRows;
            options.cols = kStartCols;
            options.killGraceMs = kShortGraceMs;
            return options;
        }

        /// The program's output so far, read as the panel reads it
        struct Output {
            String text;

            void Take(PtyProcess& pty, size_t maxBytes = kPtyMaxBufferedOutputBytes) {
                pty.Drain([this](StringView bytes) { text.append(bytes.data(), bytes.size()); }, maxBytes);
            }

            /// The text with the carriage returns of the terminal's line ends dropped, so a test compares what the program printed
            String Plain() const {
                String plain;
                for (const char each : text) {
                    if (each != '\r') {
                        plain.push_back(each);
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

#if defined(SDL_PLATFORM_APPLE) || defined(SDL_PLATFORM_LINUX)

        std::expected<UniquePtr<PtyProcess>, String> StartShell(StringView script) {
            return PtyProcess::Start(ShellOptions(script));
        }

        bool ProcessIsGone(int32_t process) {
            return ::kill(process, 0) != 0 && errno == ESRCH;
        }

        TEST(TerminalPtyTest, OutputArrives) {
            auto pty = StartShell("echo hello-from-pty");
            ASSERT_TRUE(pty.has_value()) << pty.error().c_str();
            Output output;
            EXPECT_TRUE(WaitForText(**pty, output, "hello-from-pty"));
        }

        TEST(TerminalPtyTest, WrittenLineReachesTheProgramAndIsEchoed) {
            auto pty = StartShell("read line; echo got:$line");
            ASSERT_TRUE(pty.has_value()) << pty.error().c_str();
            EXPECT_TRUE((*pty)->Write("typed\n"));
            Output output;
            EXPECT_TRUE(WaitForText(**pty, output, "got:typed"));
        }

        TEST(TerminalPtyTest, EnvironmentAndWorkingDirectoryReachTheProgram) {
            TestTempFolder folder("pty_cwd");
            PtyOptions options = ShellOptions("echo env:$BAGI_PTY_TEST:$HOME; pwd");
            options.workingDirectory = folder.PathOf(".");
            options.environment = {{"BAGI_PTY_TEST", "value1"}, {"HOME", "/replaced-home"}};
            auto pty = PtyProcess::Start(std::move(options));
            ASSERT_TRUE(pty.has_value()) << pty.error().c_str();
            Output output;
            EXPECT_TRUE(WaitForText(**pty, output, "env:value1:/replaced-home"));
            // The folder may be reached through a link (/var is /private/var on macOS): its own name is what both say
            EXPECT_TRUE(WaitForText(**pty, output, "pty_cwd"));
        }

        TEST(TerminalPtyTest, RemovedVariablePrefixesAreNotInherited) {
            // An outer IDE's variables reach the editor; one prefix names one variable, another a family
            ASSERT_TRUE(SDL_setenv_unsafe("BAGI_PTY_DROP_ONE", "x", 1) == 0);
            ASSERT_TRUE(SDL_setenv_unsafe("BAGI_PTY_FAMILY_A", "y", 1) == 0);
            ASSERT_TRUE(SDL_setenv_unsafe("BAGI_PTY_KEEP", "z", 1) == 0);
            PtyOptions options = ShellOptions("echo vars:${BAGI_PTY_DROP_ONE-none}:${BAGI_PTY_FAMILY_A-none}:${BAGI_PTY_KEEP-none}");
            options.removedVariablePrefixes = {"BAGI_PTY_DROP_ONE=", "BAGI_PTY_FAMILY_"};
            auto pty = PtyProcess::Start(std::move(options));
            SDL_unsetenv_unsafe("BAGI_PTY_DROP_ONE");
            SDL_unsetenv_unsafe("BAGI_PTY_FAMILY_A");
            SDL_unsetenv_unsafe("BAGI_PTY_KEEP");
            ASSERT_TRUE(pty.has_value()) << pty.error().c_str();
            Output output;
            EXPECT_TRUE(WaitForText(**pty, output, "vars:none:none:z"));
        }

        TEST(TerminalPtyTest, ExitCodeAndSignalAreReported) {
            {
                auto pty = StartShell("exit 3");
                ASSERT_TRUE(pty.has_value()) << pty.error().c_str();
                Output output;
                EXPECT_EQ(WaitForExit(**pty, output), 3);
            }
            {
                auto pty = StartShell("kill -KILL $$");
                ASSERT_TRUE(pty.has_value()) << pty.error().c_str();
                Output output;
                EXPECT_EQ(WaitForExit(**pty, output), -SIGKILL);
            }
        }

        TEST(TerminalPtyTest, ExitCodeWaitsForTheLastOutput) {
            auto pty = StartShell("echo last-words; exit 0");
            ASSERT_TRUE(pty.has_value()) << pty.error().c_str();
            Output output;
            // Drained to the end first: the code is never reported ahead of a byte
            const Optional<int> code = WaitForExit(**pty, output);
            EXPECT_EQ(code, 0);
            EXPECT_TRUE(output.Has("last-words"));
        }

        TEST(TerminalPtyTest, WindowSizeIsTheStartSizeAndResizeSendsSigwinch) {
            auto pty = StartShell("trap 'stty size' WINCH; stty size; echo ready; while :; do sleep 0.05; done");
            ASSERT_TRUE(pty.has_value()) << pty.error().c_str();
            Output output;
            ASSERT_TRUE(WaitForText(**pty, output, "ready"));
            EXPECT_TRUE(output.Has(Format("{} {}", kStartRows, kStartCols)));

            (*pty)->Resize(40, 120);
            EXPECT_TRUE(WaitForText(**pty, output, "40 120"));
        }

        TEST(TerminalPtyTest, SlowReaderLosesNothingAndTheBufferStaysBounded) {
            // 2 MB without a pause, then a mark: the program blocks on the full terminal while nobody reads
            auto pty = StartShell("head -c 2097152 /dev/zero | tr '\\0' 'a'; echo; echo flood-end");
            ASSERT_TRUE(pty.has_value()) << pty.error().c_str();
            ASSERT_GT(kFloodBytes, kPtyMaxBufferedOutputBytes);
            EXPECT_TRUE(WaitUntil([&] { return (*pty)->GetBufferedOutputBytes() >= kPtyMaxBufferedOutputBytes; }));
            EXPECT_LE((*pty)->GetBufferedOutputBytes(), kPtyMaxBufferedOutputBytes);

            Output output;
            Optional<int> code;
            const bool ended = WaitUntil([&] {
                output.Take(**pty, kSlowDrainBytes);
                EXPECT_LE((*pty)->GetBufferedOutputBytes(), kPtyMaxBufferedOutputBytes);
                code = (*pty)->GetExitCode();
                return code.has_value();
            });
            ASSERT_TRUE(ended);
            EXPECT_EQ(code, 0);
            const String plain = output.Plain();
            const size_t marker = plain.find("flood-end");
            ASSERT_NE(marker, String::npos);
            size_t letters = 0;
            for (const char each : plain) {
                letters += each == 'a' ? 1 : 0;
            }
            EXPECT_EQ(letters, kFloodBytes);
        }

        TEST(TerminalPtyTest, BigWriteNeverBlocksAndIsReadInFull) {
            // Canonical input: the end of the file is Ctrl-D at a line start, and lines stay under the terminal's line limit
            auto pty = StartShell("stty -echo; wc -c");
            ASSERT_TRUE(pty.has_value()) << pty.error().c_str();
            String data;
            const String line = String(kBigWriteLineBytes - 1, 'x') + "\n";
            while (data.size() < kBigWriteBytes) {
                data += line;
            }
            ASSERT_EQ(data.size(), kBigWriteBytes);
            EXPECT_TRUE((*pty)->Write(data));
            EXPECT_TRUE((*pty)->Write("\x04"));
            Output output;
            EXPECT_TRUE(WaitForText(**pty, output, Format("{}", kBigWriteBytes)));
        }

        TEST(TerminalPtyTest, WriteBeyondTheQueueIsRefused) {
            // In line mode the terminal takes input that nobody reads and drops what does not fit its line, so the queue can empty: only
            // non-canonical mode backs it up. The mode is in force once the program says so
            auto pty = StartShell("stty -icanon -echo; echo ready; sleep 60");
            ASSERT_TRUE(pty.has_value()) << pty.error().c_str();
            Output output;
            ASSERT_TRUE(WaitForText(**pty, output, "ready"));
            const String block(kPtyMaxQueuedInputBytes, 'y');
            EXPECT_TRUE((*pty)->Write(block));
            EXPECT_FALSE((*pty)->Write(block));
        }

        TEST(TerminalPtyTest, AQueueThatIsNeverEmptyHoldsUnderTwiceItsBoundAndLosesNothing) {
            TestTempFolder folder("pty_input");
            const String copy = folder.PathOf("copy");
            auto pty = StartShell(Format("stty -icanon -echo; echo ready; head -c {} > '{}'; echo copied", kStreamBytes, copy));
            ASSERT_TRUE(pty.has_value()) << pty.error().c_str();
            Output output;
            ASSERT_TRUE(WaitForText(**pty, output, "ready"));
            String stream;
            stream.reserve(kStreamBytes);
            while (stream.size() < kStreamBytes) {
                stream.push_back(static_cast<char>('a' + stream.size() % kStreamPeriod));
            }

            // The queue is filled up again before the terminal can empty it, for several times its bound
            size_t sent = 0;
            size_t held = 0;
            EXPECT_TRUE(WaitUntil([&] {
                while (sent < stream.size() && (*pty)->Write(StringView(stream).substr(sent, kStreamBlockBytes))) {
                    sent += std::min(kStreamBlockBytes, stream.size() - sent);
                }
                held = std::max(held, (*pty)->GetHeldInputBytes());
                output.Take(**pty);
                return output.Has("copied");
            }));
            EXPECT_LT(held, 2 * kPtyMaxQueuedInputBytes);
            EXPECT_TRUE(ReadFile(Path(copy)) == stream);
        }

        TEST(TerminalPtyTest, DestroyingASleepingProgramReturnsAndLeavesNoZombie) {
            auto pty = StartShell("sleep 60");
            ASSERT_TRUE(pty.has_value()) << pty.error().c_str();
            const int32_t process = (*pty)->GetProcessId();
            const auto begin = std::chrono::steady_clock::now();
            pty->reset();
            EXPECT_LT(std::chrono::steady_clock::now() - begin, kDestroyLimit);
            EXPECT_TRUE(ProcessIsGone(process));
        }

        TEST(TerminalPtyTest, DestroyingAProgramThatIgnoresHangUpIsKilledAfterTheGrace) {
            auto pty = StartShell("trap '' HUP; echo ignoring; sleep 60");
            ASSERT_TRUE(pty.has_value()) << pty.error().c_str();
            Output output;
            ASSERT_TRUE(WaitForText(**pty, output, "ignoring"));
            const int32_t process = (*pty)->GetProcessId();
            const auto begin = std::chrono::steady_clock::now();
            pty->reset();
            EXPECT_LT(std::chrono::steady_clock::now() - begin, kDestroyLimit);
            EXPECT_TRUE(ProcessIsGone(process));
        }

        TEST(TerminalPtyTest, TerminateEndsTheProgramWithASignal) {
            // Asked at once, before the child may have made its own session
            PtyOptions options = ShellOptions("sleep 60; sleep 60");
            options.killGraceMs = kHangUpGraceMs;
            auto pty = PtyProcess::Start(std::move(options));
            ASSERT_TRUE(pty.has_value()) << pty.error().c_str();
            (*pty)->Terminate();
            Output output;
            const Optional<int> code = WaitForExit(**pty, output);
            ASSERT_TRUE(code.has_value());
            EXPECT_EQ(*code, -SIGHUP);
        }

        TEST(TerminalPtyTest, MissingProgramOrFolderIsAnError) {
            PtyOptions missingProgram = ShellOptions("true");
            missingProgram.arguments = {"/bagi-no-such-folder/no-such-program"};
            EXPECT_FALSE(PtyProcess::Start(std::move(missingProgram)).has_value());

            PtyOptions missingName;
            missingName.arguments = {"bagi-no-such-program-name"};
            EXPECT_FALSE(PtyProcess::Start(std::move(missingName)).has_value());

            PtyOptions relative;
            relative.arguments = {"./sh"};
            EXPECT_FALSE(PtyProcess::Start(std::move(relative)).has_value());

            PtyOptions missingFolder = ShellOptions("true");
            missingFolder.workingDirectory = "/bagi-no-such-folder";
            EXPECT_FALSE(PtyProcess::Start(std::move(missingFolder)).has_value());

            PtyOptions empty;
            EXPECT_FALSE(PtyProcess::Start(std::move(empty)).has_value());
        }

#elif !defined(SDL_PLATFORM_WINDOWS)

        TEST(TerminalPtyTest, StartIsAnErrorWithoutPseudoTerminals) {
            auto pty = PtyProcess::Start(ShellOptions("true"));
            EXPECT_FALSE(pty.has_value());
        }

#endif

    }  // namespace

}  // namespace BECore::Tests
