#include <BECore/File/File.h>
#include <BECore/File/Path.h>
#include <BECore/Utils/AsciiText.h>
#include <BECore/Utils/ChildProcess.h>
#include <BECore/Utils/WindowsProcessText.h>
#include <Common/TempPath.h>
#include <Common/Wait.h>
#include <SDL3/SDL_platform_defines.h>
#include <SDL3/SDL_stdinc.h>
#include <atomic>
#include <chrono>
#include <gtest/gtest.h>
#if !defined(SDL_PLATFORM_WINDOWS)
#include <csignal>
#endif

namespace BECore::Tests {

    namespace {

        // The build machine has cmake: ctest and the presets need it
        constexpr StringView kTool = "cmake";

        constexpr StringView kLongSleepSeconds = "60";
        constexpr size_t kLongLineBytes = 200'000;
        constexpr size_t kShortLineLimit = 1024;

        /// The lines of a child as they arrive, until it ends
        struct Followed {
            UniquePtr<ChildProcess> child;
            Vector<String> lines;
            Optional<int> exitCode;

            /// Polls until @p done answers true; false when the time limit passed first
            bool Until(FunctionRef<bool()> done) {
                Vector<String> arrived;
                return WaitUntil([this, &done, &arrived] {
                    if (done()) {
                        return true;
                    }
                    exitCode = child->Poll(arrived);
                    lines.insert(lines.end(), arrived.begin(), arrived.end());
                    return done();
                });
            }

            bool UntilEnd() {
                return Until([this] { return exitCode.has_value(); });
            }

            bool Has(StringView line) const {
                return std::any_of(lines.begin(), lines.end(), [line](const String& each) { return StringView(each) == line; });
            }
        };

        Followed Follow(ChildProcessOptions options) {
            auto child = ChildProcess::Start(std::move(options));
            EXPECT_TRUE(child.has_value()) << (child ? "" : child.error().c_str());
            Followed followed;
            if (child) {
                followed.child = std::move(*child);
            }
            return followed;
        }

        ChildProcessOptions Command(std::initializer_list<StringView> arguments) {
            ChildProcessOptions options;
            for (const StringView argument : arguments) {
                options.arguments.emplace_back(argument);
            }
            return options;
        }

    }  // namespace

    TEST(ChildProcessTest, GivesWholeLinesAndTheExitCode) {
        TestTempFolder folder("ChildProcessTest");
        // The first line is written in two pieces with a pause between them, the last one has no end
        const String script = folder.Write("lines.cmake", "execute_process(COMMAND \"${CMAKE_COMMAND}\" -E echo_append par)\n"
                                                          "execute_process(COMMAND \"${CMAKE_COMMAND}\" -E sleep 0.2)\n"
                                                          "execute_process(COMMAND \"${CMAKE_COMMAND}\" -E echo tial)\n"
                                                          "execute_process(COMMAND \"${CMAKE_COMMAND}\" -E cat windows.txt)\n");
        folder.Write("windows.txt", "one\r\n\r\nlast");
        ChildProcessOptions options = Command({kTool, "-P", script});
        options.workingDirectory = folder.PathOf(".");
        std::atomic<uint32_t> told{0};
        options.onActivity = [&told] { ++told; };

        Followed followed = Follow(std::move(options));
        ASSERT_TRUE(followed.child);
        ASSERT_TRUE(followed.UntilEnd());

        EXPECT_EQ(*followed.exitCode, 0) << followed.child->GetErrorTail().c_str();
        EXPECT_EQ(followed.lines, (Vector<String>{"partial", "one", "", "last"}));
        EXPECT_GT(told.load(), 0u);
    }

    TEST(ChildProcessTest, LongLineArrivesWholeAndOneOverTheLimitIsDropped) {
        TestTempFolder folder("ChildProcessTest");
        const String longLine(kLongLineBytes, 'x');
        const String file = folder.Write("long.txt", Format("{}\nafter\n", longLine));

        Followed whole = Follow(Command({kTool, "-E", "cat", file}));
        ASSERT_TRUE(whole.child);
        ASSERT_TRUE(whole.UntilEnd());
        EXPECT_EQ(whole.lines, (Vector<String>{longLine, "after"}));

        ChildProcessOptions options = Command({kTool, "-E", "cat", file});
        options.maxLineBytes = kShortLineLimit;
        Followed dropped = Follow(std::move(options));
        ASSERT_TRUE(dropped.child);
        ASSERT_TRUE(dropped.UntilEnd());
        EXPECT_EQ(dropped.lines, (Vector<String>{"after"}));
    }

    TEST(ChildProcessTest, FailureGivesItsCodeAndTheEndOfStandardError) {
        TestTempFolder folder("ChildProcessTest");
        ChildProcessOptions options = Command({kTool, "-P", folder.Write("fail.cmake", "message(FATAL_ERROR \"a long story that ends with WHY\")\n")});
        options.errorTailBytes = 16;

        Followed followed = Follow(std::move(options));
        ASSERT_TRUE(followed.child);
        ASSERT_TRUE(followed.UntilEnd());

        EXPECT_NE(*followed.exitCode, 0);
        const String tail = followed.child->GetErrorTail();
        EXPECT_EQ(tail.size(), 16u);
        EXPECT_NE(tail.find("WHY"), String::npos) << tail.c_str();
    }

    TEST(ChildProcessTest, RemovedVariableDoesNotReachTheChildAndItsFolderEndsItsPath) {
        SDL_setenv_unsafe("BAGI_CHILD_REMOVED", "secret", 1);
        SDL_setenv_unsafe("BAGI_CHILD_KEPT", "kept", 1);
        const Optional<String> program = FindProgram(kTool);
        ASSERT_TRUE(program.has_value());
        ChildProcessOptions options = Command({*program, "-E", "environment"});
        options.removedVariables = {"BAGI_CHILD_REMOVED"};

        Followed followed = Follow(std::move(options));
        ASSERT_TRUE(followed.child);
        ASSERT_TRUE(followed.UntilEnd());
        SDL_unsetenv_unsafe("BAGI_CHILD_REMOVED");
        SDL_unsetenv_unsafe("BAGI_CHILD_KEPT");

        EXPECT_TRUE(followed.Has("BAGI_CHILD_KEPT=kept"));
        bool pathEndsWithTheFolder = false;
        for (const String& line : followed.lines) {
            EXPECT_EQ(line.find("BAGI_CHILD_REMOVED"), String::npos);
            if (line.rfind("PATH=", 0) == 0 || line.rfind("Path=", 0) == 0) {
                const StringView folder = PathParent(*program);
                pathEndsWithTheFolder = line.size() > folder.size() && StringView(line).substr(line.size() - folder.size()) == folder;
            }
        }
        EXPECT_TRUE(pathEndsWithTheFolder);
    }

    TEST(ChildProcessTest, OutputIsReadWhileTheChildRunsAndTerminateEndsIt) {
        TestTempFolder folder("ChildProcessTest");
        const String script = folder.Write("wait.cmake", Format("execute_process(COMMAND \"${{CMAKE_COMMAND}}\" -E echo started)\n"
                                                                "execute_process(COMMAND \"${{CMAKE_COMMAND}}\" -E sleep {})\n",
                                                                kLongSleepSeconds));
        Followed followed = Follow(Command({kTool, "-P", script}));
        ASSERT_TRUE(followed.child);
        ASSERT_TRUE(followed.Until([&followed] { return followed.Has("started"); }));
        EXPECT_FALSE(followed.exitCode.has_value());

        followed.child->Terminate();
        ASSERT_TRUE(followed.UntilEnd());
        EXPECT_NE(*followed.exitCode, 0);
    }

    TEST(ChildProcessTest, DestroyingARunningChildDoesNotWaitForItsOwnEnd) {
        const auto begin = std::chrono::steady_clock::now();
        {
            Followed followed = Follow(Command({kTool, "-E", "sleep", kLongSleepSeconds}));
            ASSERT_TRUE(followed.child);
        }
        EXPECT_LT(std::chrono::steady_clock::now() - begin, kWaitLimit);
    }

#if !defined(SDL_PLATFORM_WINDOWS)
    // A shell is what the test starts, to have a program that ignores the request to end and one that leaves another behind

    TEST(ChildProcessTest, ChildThatIgnoresTheRequestIsKilledAfterTheGrace) {
        ChildProcessOptions options = Command({"/bin/sh", "-c", "trap '' TERM; echo started; sleep 60"});
        options.killGraceMs = 100;
        Followed followed = Follow(std::move(options));
        ASSERT_TRUE(followed.child);
        ASSERT_TRUE(followed.Until([&followed] { return followed.Has("started"); }));

        followed.child->Terminate();
        ASSERT_TRUE(followed.UntilEnd());
        EXPECT_LT(*followed.exitCode, 0) << "ended by a signal";
    }

    TEST(ChildProcessTest, LinesOfStandardErrorComeOnlyWhenAskedForAndStayInTheTail) {
        // The last error line has no end
        constexpr StringView kBothOutputs = "echo first >&2; echo output; printf unended >&2";

        Followed silent = Follow(Command({"/bin/sh", "-c", kBothOutputs}));
        ASSERT_TRUE(silent.child);
        ASSERT_TRUE(silent.UntilEnd());
        EXPECT_EQ(silent.lines, (Vector<String>{"output"}));

        ChildProcessOptions options = Command({"/bin/sh", "-c", kBothOutputs});
        options.errorLines = true;
        Followed followed = Follow(std::move(options));
        ASSERT_TRUE(followed.child);
        ASSERT_TRUE(followed.UntilEnd());
        EXPECT_EQ(followed.lines.size(), 3u);
        EXPECT_TRUE(followed.Has("first"));
        EXPECT_TRUE(followed.Has("output"));
        EXPECT_TRUE(followed.Has("unended"));
        EXPECT_NE(followed.child->GetErrorTail().find("first"), String::npos);
    }

    TEST(ChildProcessTest, EndOfTheChildDoesNotWaitForWhatItLeftBehind) {
        // The process left behind holds both pipes open for longer than the wait may take
        Followed followed = Follow(Command({"/bin/sh", "-c", "sleep 120 & echo $!"}));
        ASSERT_TRUE(followed.child);
        ASSERT_TRUE(followed.UntilEnd());
        ASSERT_EQ(followed.lines.size(), 1u);
        const int leftBehind = SDL_atoi(followed.lines.front().c_str());
        ASSERT_GT(leftBehind, 0);
        EXPECT_EQ(::kill(leftBehind, SIGKILL), 0) << "it was still there when the end was told";
    }
#endif

    TEST(ChildProcessTest, MissingProgramIsAnErrorThatNamesIt) {
        const auto missing = ChildProcess::Start(Command({"bagi-no-such-tool-0xC0FFEE"}));
        ASSERT_FALSE(missing.has_value());
        EXPECT_NE(missing.error().find("bagi-no-such-tool-0xC0FFEE"), String::npos) << missing.error().c_str();
        EXPECT_FALSE(ChildProcess::Start({}).has_value());
    }

#if !defined(SDL_PLATFORM_WINDOWS)
    TEST(ChildProcessTest, ProgramIsFoundOnThePathAndInTheUsualFolders) {
        const Vector<String> folders = ProgramSearchFolders("/first:relative::/second", "/home/x");
        ASSERT_GE(folders.size(), 5u);
        EXPECT_EQ(folders[0], "/first");
        EXPECT_EQ(folders[1], "/second");
        EXPECT_EQ(folders[2], "/home/x/.local/bin");
        EXPECT_NE(std::find(folders.begin(), folders.end(), String("/opt/homebrew/bin")), folders.end());
        EXPECT_EQ(std::find(folders.begin(), folders.end(), String("relative")), folders.end());

        TestTempFolder folder("ChildProcessTest");
        const String runnable = folder.Write("home/.local/bin/agent", "#!/bin/sh\n");
        folder.Write("plain/agent", "no right to run\n");
        MakeExecutable(Path(StringView(runnable)));
        const Vector<String> search = {folder.PathOf("plain"), folder.PathOf("home/.local/bin")};

        EXPECT_EQ(FindProgramIn("agent", search), Optional<String>(runnable));
        EXPECT_EQ(FindProgramIn(runnable, {}), Optional<String>(runnable));
        EXPECT_FALSE(FindProgramIn(folder.PathOf("plain/agent"), search).has_value());
        EXPECT_FALSE(FindProgramIn("bagi-no-such-tool-0xC0FFEE", search).has_value());
    }
#endif

    TEST(ChildProcessTest, EnvironmentDropsAddsAndExtendsThePath) {
        SDL_setenv_unsafe("BAGI_ENV_REMOVED", "1", 1);
        SDL_setenv_unsafe("BAGI_ENV_PREFIX_ONE", "1", 1);
        SDL_setenv_unsafe("BAGI_ENV_REPLACED", "old", 1);
        const Vector<String> removedNames = {"BAGI_ENV_REMOVED"};
        const Vector<String> removedPrefixes = {"BAGI_ENV_PREFIX_"};
        const Vector<Pair<String, String>> added = {{String("BAGI_ENV_REPLACED"), String("new")}};
        const auto environment = ChildEnvironment({.removedNames = removedNames, .removedPrefixes = removedPrefixes, .added = added, .pathFolder = "bagi-program-folder"});
        const Vector<String> pathRemoved = {"PATH"};
        const auto withoutPath = ChildEnvironment({.removedNames = pathRemoved, .pathFolder = "bagi-program-folder"});
        SDL_unsetenv_unsafe("BAGI_ENV_REMOVED");
        SDL_unsetenv_unsafe("BAGI_ENV_PREFIX_ONE");
        SDL_unsetenv_unsafe("BAGI_ENV_REPLACED");
        ASSERT_TRUE(environment.has_value()) << environment.error().c_str();
        ASSERT_TRUE(withoutPath.has_value()) << withoutPath.error().c_str();

        uint32_t replaced = 0;
        uint32_t extended = 0;
        for (const String& entry : *environment) {
            EXPECT_EQ(entry.find("BAGI_ENV_REMOVED="), String::npos);
            EXPECT_EQ(entry.find("BAGI_ENV_PREFIX_"), String::npos);
            replaced += entry.find("BAGI_ENV_REPLACED=") == 0;
            extended += AsciiText::StartsWithIgnoreCase(entry, "PATH=") && AsciiText::EndsWithIgnoreCase(entry, "bagi-program-folder");
        }
        EXPECT_EQ(replaced, 1u);
        EXPECT_EQ(extended, 1u);
        ASSERT_FALSE(environment->empty());
        EXPECT_EQ(environment->back(), "BAGI_ENV_REPLACED=new");
        EXPECT_NE(std::find(withoutPath->begin(), withoutPath->end(), String("PATH=bagi-program-folder")), withoutPath->end());
    }

    TEST(ChildProcessTest, BatchFileIsKnownByTheNameWindowsReads) {
        for (const StringView name : {"x.cmd", "x.BAT", "x.cmd.", "x.cmd ", "x.bat. .", "C:/a folder/x.Cmd"}) {
            EXPECT_TRUE(WindowsProcessText::IsBatchFile(name)) << String(name).c_str();
        }
        for (const StringView name : {"x.cmd.exe", "cmd", "x.cmdx", "x.cmd/tool.exe", ""}) {
            EXPECT_FALSE(WindowsProcessText::IsBatchFile(name)) << String(name).c_str();
        }
    }

#if defined(SDL_PLATFORM_WINDOWS)
    TEST(ChildProcessTest, BatchFileSpelledWithATrailingDotIsRefused) {
        TestTempFolder folder("ChildProcessTest");
        String batch = folder.Write("x.cmd", "@echo off\r\n");
        std::replace(batch.begin(), batch.end(), '/', '\\');
        batch.push_back('.');

        const auto started = ChildProcess::Start(Command({batch}));
        ASSERT_FALSE(started.has_value());
        EXPECT_NE(started.error().find("a batch file needs a shell"), String::npos) << started.error().c_str();
    }
#endif

}  // namespace BECore::Tests
