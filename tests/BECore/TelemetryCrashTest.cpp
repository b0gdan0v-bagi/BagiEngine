#include <BECore/File/File.h>
#include <BECore/Format/Format.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Telemetry/Telemetry.h>
#include <BECore/TelemetryTestSupport.h>
#include <BECore/Utils/ChildProcess.h>
#include <BECore/Utils/EngineVersion.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/Wait.h>
#include <SDL3/SDL_platform_defines.h>
#include <SDL3/SDL_stdinc.h>
#include <cstdlib>
#include <gtest/gtest.h>
#if !defined(SDL_PLATFORM_WINDOWS)
#include <csignal>
#endif

namespace BECore::Tests {
    namespace {

        /// Set for the child process alone: what CrashingChild does, and the save folder it does it in
        constexpr const char* kModeVariable = "BAGI_TELEMETRY_CRASH_MODE";
        constexpr const char* kSaveVariable = "BAGI_TELEMETRY_CRASH_SAVE";

        class TelemetryCrashTest : public ::testing::Test {
        protected:
            /// Runs this executable again as CrashingChild and returns how it ended
            Optional<int> CrashAChild(const char* mode) {
                const auto executable = WeaklyCanonicalPath(testing::internal::GetArgvs().front().c_str());
                EXPECT_TRUE(executable.has_value());
                ChildProcessOptions options;
                options.arguments = {executable.value_or(String()), "--gtest_filter=TelemetryCrashTest.CrashingChild", "--gtest_catch_exceptions=0"};
                // The shard of this test would leave the child's case out
                options.removedVariables = {"GTEST_SHARD_INDEX", "GTEST_TOTAL_SHARDS", "GTEST_SHARD_STATUS_FILE", "GTEST_OUTPUT"};
                SDL_setenv_unsafe(kModeVariable, mode, 1);
                SDL_setenv_unsafe(kSaveVariable, _save.CStr(), 1);
                auto child = ChildProcess::Start(std::move(options));
                SDL_unsetenv_unsafe(kModeVariable);
                SDL_unsetenv_unsafe(kSaveVariable);
                if (!child) {
                    ADD_FAILURE() << child.error().c_str();
                    return std::nullopt;
                }
                Vector<String> lines;
                Optional<int> exitCode;
                EXPECT_TRUE(WaitUntil([&child, &lines, &exitCode] {
                    exitCode = (*child)->Poll(lines);
                    return exitCode.has_value();
                }));
                return exitCode;
            }

            /// The crash reports in the channel's folder
            Vector<Path> Reports() const {
                Vector<Path> reports;
                const Path channel = _save / TelemetrySpool::kFolderName;
                if (PathExists(channel)) {
                    EXPECT_TRUE(WalkDirectory(channel, WalkMode::Folder, [&reports, &channel](StringView name, FileKind) {
                                    if (name.ends_with(TelemetrySpool::kReportExtension)) {
                                        reports.push_back(channel / name);
                                    }
                                    return true;
                                }).has_value());
                }
                return reports;
            }

            TestTempFolder _folder{"telemetry_crash"};
            Path _save{_folder.PathOf("save")};
            TelemetryTestClock _clock;
        };

        /// Whether the report holds this line, or a line that begins so
        bool Holds(StringView report, StringView text) {
            return report.find(text) != StringView::npos;
        }

    }  // namespace

    TEST_F(TelemetryCrashTest, CrashingChild) {
        const char* mode = std::getenv(kModeVariable);
        const char* save = std::getenv(kSaveVariable);
        if (mode == nullptr || save == nullptr) {
            GTEST_SKIP() << "the body of a child process of the tests below";
        }
        Telemetry telemetry;
        telemetry.Open(MakeTelemetryOptions(_clock, {}, Path(save)));
        if (StringView(mode) != "unasked") {
            telemetry.SetConsent(TelemetryConsent::Granted);
        }
        if (StringView(mode) == "denied") {
            telemetry.SetConsent(TelemetryConsent::Denied);
        }
        LOG_INFO("the line before the crash");
        LogEvent::Flush();
        if (StringView(mode) == "abort") {
            std::abort();
        }
        volatile int* nowhere = nullptr;
        *nowhere = 1;
    }

    TEST_F(TelemetryCrashTest, AFaultLeavesAReport) {
        const Optional<int> exitCode = CrashAChild("fault");
        ASSERT_TRUE(exitCode.has_value());
        EXPECT_NE(*exitCode, 0);

        const Vector<Path> reports = Reports();
        ASSERT_EQ(reports.size(), 1u);
        const String report = ReadFile(reports[0]);
#if defined(SDL_PLATFORM_WINDOWS)
        EXPECT_TRUE(Holds(report, "kind: exception\nreason: exception 0xC0000005\n")) << report.c_str();
#else
        EXPECT_TRUE(Holds(report, "kind: signal\nreason: SIGSEGV\n")) << report.c_str();
#endif
        EXPECT_TRUE(Holds(report, Format("\nengine: {}\n", kEngineVersion))) << report.c_str();
        EXPECT_TRUE(Holds(report, "\napp: TestApp\nappVersion: 1.2.3\ncontentVersion: ")) << report.c_str();
        EXPECT_TRUE(Holds(report, "\nimage: 0x")) << report.c_str();
        EXPECT_TRUE(Holds(report, "[Info] the line before the crash\n")) << report.c_str();
        EXPECT_TRUE(Holds(report, "\nstack:\n")) << report.c_str();
        EXPECT_FALSE(Holds(report, "\nstack:\nlog:\n")) << report.c_str();
    }

    TEST_F(TelemetryCrashTest, AnAbortLeavesAReport) {
        const Optional<int> exitCode = CrashAChild("abort");
        ASSERT_TRUE(exitCode.has_value());
        EXPECT_NE(*exitCode, 0);
#if !defined(SDL_PLATFORM_WINDOWS)
        ASSERT_EQ(Reports().size(), 1u);
        const String report = ReadFile(Reports()[0]);
        EXPECT_TRUE(Holds(report, "reason: SIGABRT\n")) << report.c_str();
#endif
    }

    TEST_F(TelemetryCrashTest, ACrashWithoutConsentLeavesNothing) {
        const Optional<int> exitCode = CrashAChild("unasked");
        ASSERT_TRUE(exitCode.has_value());
        EXPECT_NE(*exitCode, 0);
        EXPECT_FALSE(PathExists(_save / TelemetrySpool::kFolderName));
    }

    TEST_F(TelemetryCrashTest, ACrashAfterADenyLeavesNoReport) {
        const Optional<int> exitCode = CrashAChild("denied");
        ASSERT_TRUE(exitCode.has_value());
        EXPECT_NE(*exitCode, 0);
        EXPECT_TRUE(Reports().empty());
    }

#if !defined(SDL_PLATFORM_WINDOWS)
    TEST_F(TelemetryCrashTest, TheHandlerIsThereOnlyWhileTheChannelRecords) {
        const auto handler = [] {
            struct sigaction current{};
            sigaction(SIGSEGV, nullptr, &current);
            return reinterpret_cast<void*>(current.sa_sigaction);
        };
        void* const before = handler();
        {
            Telemetry telemetry;
            telemetry.Open(MakeTelemetryOptions(_clock, {}, _save));
            EXPECT_EQ(handler(), before);
            telemetry.SetConsent(TelemetryConsent::Granted);
            EXPECT_NE(handler(), before);
            telemetry.SetConsent(TelemetryConsent::Denied);
            EXPECT_EQ(handler(), before);
            telemetry.SetConsent(TelemetryConsent::Granted);
            telemetry.Close();
            EXPECT_EQ(handler(), before);
            telemetry.Open(MakeTelemetryOptions(_clock, {}, _save));
            EXPECT_NE(handler(), before);
        }
        EXPECT_EQ(handler(), before) << "a channel that dies unclosed gives the signals back";
    }
#endif

}  // namespace BECore::Tests
