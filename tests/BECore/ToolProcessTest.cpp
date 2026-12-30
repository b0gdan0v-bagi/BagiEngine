#include <BECore/File/File.h>
#include <BECore/Utils/ToolProcess.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/Wait.h>
#include <SDL3/SDL_platform_defines.h>
#include <SDL3/SDL_stdinc.h>
#include <chrono>
#include <gtest/gtest.h>
#if defined(SDL_PLATFORM_WINDOWS)
#include <BECore/Utils/WideText.h>
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace BECore::Tests {

    namespace {

        // The build machine has cmake: ctest and the presets need it
        constexpr StringView kTool = "cmake";

        constexpr uint32_t kQuickLimitMs = 200;
        constexpr StringView kLongSleepSeconds = "60";
        constexpr std::chrono::seconds kStoppedWellBefore{50};
        constexpr size_t kBigFileBytes = 200'000;
        constexpr size_t kSmallOutputLimit = 1024;
        constexpr int kChattyLines = 3000;
        constexpr size_t kChattyOutputLimit = 16 * 1024 * 1024;

        std::expected<ToolResult, String> RunCommand(std::initializer_list<StringView> arguments, const ToolRunLimits& limits = {}) {
            const Vector<StringView> argv(arguments);
            return RunTool(Span<const StringView>(argv.data(), argv.size()), limits);
        }

    }  // namespace

    TEST(ToolProcessTest, CollectsExitCodeAndStandardOutput) {
        const auto result = RunCommand({kTool, "--version"});
        const ToolResult& tool = Require(result);
        EXPECT_EQ(tool.exitCode, 0);
        EXPECT_TRUE(tool.standardOutput.rfind("cmake version", 0) == 0) << tool.standardOutput.c_str();
    }

    TEST(ToolProcessTest, NonZeroExitIsAResultWithItsStandardError) {
        TestTempFolder folder("ToolProcessTest");
        const auto result = RunCommand({kTool, "-E", "cat", folder.PathOf("missing.txt")});
        const ToolResult& tool = Require(result);
        EXPECT_NE(tool.exitCode, 0);
        EXPECT_FALSE(tool.standardError.empty());
        EXPECT_TRUE(tool.standardOutput.empty()) << tool.standardOutput.c_str();
    }

    TEST(ToolProcessTest, MissingProgramIsAnErrorThatNamesIt) {
        const auto result = RunCommand({"bagi-no-such-tool-0xC0FFEE"});
        ASSERT_FALSE(result.has_value());
        EXPECT_NE(result.error().find("bagi-no-such-tool-0xC0FFEE"), String::npos) << result.error().c_str();
    }

    TEST(ToolProcessTest, NoProgramIsAnError) {
        EXPECT_FALSE(RunTool({}).has_value());
        EXPECT_FALSE(RunCommand({""}).has_value());
    }

    TEST(ToolProcessTest, OutputOverTheLimitStopsAndRefusesTheTool) {
        TestTempFolder folder("ToolProcessTest");
        folder.Write("big.txt", String(kBigFileBytes, 'x'));
        ToolRunLimits limits;
        limits.maxOutputBytes = kSmallOutputLimit;
        const auto result = RunCommand({kTool, "-E", "cat", folder.PathOf("big.txt")}, limits);
        ASSERT_FALSE(result.has_value());
        EXPECT_NE(result.error().find("wrote more than"), String::npos) << result.error().c_str();
    }

    TEST(ToolProcessTest, TimeoutKillsTheToolAndSaysSo) {
        ToolRunLimits limits;
        limits.timeoutMs = kQuickLimitMs;
        const auto begin = std::chrono::steady_clock::now();
        const auto result = RunCommand({kTool, "-E", "sleep", kLongSleepSeconds}, limits);
        const auto elapsed = std::chrono::steady_clock::now() - begin;
        ASSERT_FALSE(result.has_value());
        EXPECT_NE(result.error().find("did not end"), String::npos) << result.error().c_str();
        EXPECT_LT(elapsed, kStoppedWellBefore);
    }

    TEST(ToolProcessTest, ACancelKillsTheToolAndSaysSo) {
        const std::atomic<bool> cancel{true};
        const auto begin = std::chrono::steady_clock::now();
        const auto result = RunCommand({kTool, "-E", "sleep", kLongSleepSeconds}, ToolRunLimits{.cancel = &cancel});
        const auto elapsed = std::chrono::steady_clock::now() - begin;
        ASSERT_FALSE(result.has_value());
        EXPECT_NE(result.error().find("was cancelled"), String::npos) << result.error().c_str();
        EXPECT_LT(elapsed, kStoppedWellBefore);
    }

    TEST(ToolProcessTest, TwoFullPipesDoNotBlockEachOther) {
        // A pipe holds some tens of kilobytes: a reader that drains one output to its end before the other would hang here
        TestTempFolder folder("ToolProcessTest");
        const String script = Format("foreach(i RANGE {})\n"
                                     "  message(STATUS \"out ${{i}} 0123456789012345678901234567890123456789\")\n"
                                     "  message(WARNING \"err ${{i}} 0123456789012345678901234567890123456789\")\n"
                                     "endforeach()\n",
                                     kChattyLines);
        ToolRunLimits limits;
        limits.maxOutputBytes = kChattyOutputLimit;
        const auto result = RunCommand({kTool, "-P", folder.Write("chatty.cmake", script)}, limits);
        const ToolResult& tool = Require(result);
        EXPECT_EQ(tool.exitCode, 0);
        EXPECT_NE(tool.standardOutput.find(Format("out {} ", kChattyLines)), String::npos);
        EXPECT_NE(tool.standardError.find(Format("err {} ", kChattyLines)), String::npos);
    }

    TEST(ToolProcessTest, ArgumentsReachTheToolAsTheyAre) {
        // Windows joins the arguments into one command line that the tool splits again: blanks, quotes and backslashes before a quote must
        // come back unchanged
        TestTempFolder folder("ToolProcessTest");
        const String script = "foreach(i RANGE 3 ${CMAKE_ARGC})\n"
                              "  if(i LESS CMAKE_ARGC)\n"
                              "    message(STATUS \"<${CMAKE_ARGV${i}}>\")\n"
                              "  endif()\n"
                              "endforeach()\n";
        const StringView arguments[] = {"two words", "a\"quote", R"(back\slash)", R"(trailing\)", R"(slash\"quote)", ""};
        const String scriptPath = folder.Write("args.cmake", script);
        Vector<StringView> argv = {kTool, "-P", scriptPath};
        argv.insert(argv.end(), std::begin(arguments), std::end(arguments));
        const auto result = RunTool(Span<const StringView>(argv.data(), argv.size()));
        const ToolResult& tool = Require(result);
        EXPECT_EQ(tool.exitCode, 0) << tool.standardError.c_str();
        for (const StringView argument : arguments) {
            EXPECT_NE(tool.standardOutput.find(Format("<{}>", argument)), String::npos) << tool.standardOutput.c_str();
        }
    }

    TEST(ToolProcessTest, AVariableReachesTheProgramItIsGivenToAndATakenOneReachesNoProgram) {
        TestTempFolder folder("ToolProcessTest");
        folder.Write("say.cmake", "file(WRITE \"${OUT}\" \"[$ENV{BAGI_TEST_SECRET}]\")\n");
        const auto command = [&folder](const char* out) { return Vector<String>{String(kTool.data(), kTool.size()), Format("-DOUT={}", folder.PathOf(out)), "-P", folder.PathOf("say.cmake")}; };

        const Vector<String> given = command("given.txt");
        const Vector<EnvironmentVariable> variables{{"BAGI_TEST_SECRET", "handed over"}};
        ASSERT_TRUE(StartDetachedProgramWith({given.data(), given.size()}, {variables.data(), variables.size()}).has_value());
        // Nothing tells when a detached program ends: its file does
        EXPECT_TRUE(WaitUntil([&] { return ReadTextFile(folder.PathOf("given.txt")).value_or("") == "[handed over]"; }));

        ASSERT_EQ(SDL_setenv_unsafe("BAGI_TEST_SECRET", "inherited", 1), 0);
        EXPECT_EQ(TakeEnvironmentVariable("BAGI_TEST_SECRET"), Optional<String>("inherited"));
        EXPECT_FALSE(TakeEnvironmentVariable("BAGI_TEST_SECRET").has_value());
        const Vector<String> after = command("after.txt");
        const Vector<StringView> argv(after.begin(), after.end());
        ASSERT_TRUE(RunTool({argv.data(), argv.size()}).has_value());
        EXPECT_EQ(ReadTextFile(folder.PathOf("after.txt")).value_or(""), "[]");
    }

    TEST(ToolProcessTest, ATakenVariableComesBackAsUtf8AndAnEmptyOneIsNothingButGoes) {
        constexpr const char* kName = "BAGI_TEST_TAKEN";
        const auto set = [kName](const char* value) {
#if defined(SDL_PLATFORM_WINDOWS)
            // The wide call: SDL's and the C runtime's narrow ones read ANSI
            ASSERT_NE(SetEnvironmentVariableW(WideText(kName).Get(), WideText(value).Get()), 0);
#else
            ASSERT_EQ(SDL_setenv_unsafe(kName, value, 1), 0);
#endif
        };
        set("ключ/語");
        EXPECT_EQ(TakeEnvironmentVariable(kName), Optional<String>(String("ключ/語")));

        set("");
        EXPECT_FALSE(TakeEnvironmentVariable(kName).has_value());
#if defined(SDL_PLATFORM_WINDOWS)
        EXPECT_EQ(GetEnvironmentVariableW(WideText(kName).Get(), nullptr, 0), 0U);
#else
        EXPECT_EQ(std::getenv(kName), nullptr);
#endif
    }

    TEST(ToolProcessTest, FindShaderToolTakesAToolThatRunsAndRefusesOneThatDoesNot) {
        const Optional<String> found = FindShaderTool(kTool);
        ASSERT_TRUE(found.has_value());
        EXPECT_FALSE(found->empty());
        EXPECT_FALSE(FindShaderTool("bagi-no-such-tool-0xC0FFEE").has_value());
    }

#if defined(SDL_PLATFORM_WINDOWS)
    TEST(ToolProcessTest, ABatchFileIsRefusedInEverySpelling) {
        TestTempFolder folder("ToolProcessTest");
        String batch = folder.Write("x.cmd", "@exit 0\r\n");
        std::replace(batch.begin(), batch.end(), '/', '\\');

        for (const StringView tail : {"", ".", " "}) {
            const String program = Format("{}{}", batch, tail);
            const auto result = RunCommand({program});
            EXPECT_FALSE(result.has_value()) << program.c_str();
            if (!result.has_value()) {
                EXPECT_NE(result.error().find("a batch file needs a shell"), String::npos) << result.error().c_str();
            }
        }
    }
#endif

}  // namespace BECore::Tests
