#include <BECore/Assert/AssertEvent.h>
#include <BECore/File/File.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Telemetry/Telemetry.h>
#include <BECore/Telemetry/TelemetryCrashReport.h>
#include <BECore/TelemetryTestSupport.h>
#include <BECore/Utils/ChildProcess.h>
#include <BECore/Utils/EngineVersion.h>
#include <Common/AssertBridge.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/Wait.h>
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_platform_defines.h>
#include <SDL3/SDL_stdinc.h>
#include <cstdlib>
#include <gtest/gtest.h>
#if !defined(SDL_PLATFORM_WINDOWS)
#include <csignal>
#endif

// Windows only: ASan's handler of an access violation ends the process before the unhandled exception filter the engine sets
#if defined(SDL_PLATFORM_WINDOWS) && defined(__has_feature)
#if __has_feature(address_sanitizer)
#define BE_TEST_CHILD_NEEDS_OWN_FAULTS 1
#endif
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
#if defined(BE_TEST_CHILD_NEEDS_OWN_FAULTS)
                const char* inherited = std::getenv("ASAN_OPTIONS");
                const Optional<String> parentOptions = inherited != nullptr ? Optional<String>(String(inherited)) : std::nullopt;
                SDL_setenv_unsafe("ASAN_OPTIONS", Format("{}:handle_segv=0", parentOptions.value_or(String())).c_str(), 1);
#endif
                auto child = ChildProcess::Start(std::move(options));
#if defined(BE_TEST_CHILD_NEEDS_OWN_FAULTS)
                if (parentOptions) {
                    SDL_setenv_unsafe("ASAN_OPTIONS", parentOptions->c_str(), 1);
                } else {
                    SDL_unsetenv_unsafe("ASAN_OPTIONS");
                }
#endif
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

            /// A channel that records into the folder, as a run of the app has it
            void OpenGranted(Telemetry& telemetry, const TelemetryLimits& limits = {}) {
                telemetry.Open(MakeTelemetryOptions(_clock, limits, _save));
                telemetry.SetConsent(TelemetryConsent::Granted);
            }

            /// The crash records the next run sends: the lines of the pieces it delivers that are one
            Vector<String> SendByTheNextRun() {
                Telemetry telemetry;
                telemetry.Open(MakeTelemetryOptions(_clock, {}, _save));
                FakeTelemetryTransport& fake = SetFakeTransport(telemetry);
                constexpr int kEnough = 20;
                for (int i = 0; i < kEnough; ++i) {
                    telemetry.Update(_clock.now);
                }
                Vector<String> records;
                for (const FakeTelemetryTransport::Post& post : fake.delivered) {
                    StringView rest(post.bytes);
                    while (!rest.empty()) {
                        const StringView line = rest.substr(0, rest.find('\n'));
                        rest.remove_prefix(std::min(line.size() + 1, rest.size()));
                        if (line.starts_with("{\"event\":\"TelemetryCrash\"")) {
                            records.emplace_back(line.data(), line.size());
                        }
                    }
                }
                return records;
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

    TEST_F(TelemetryCrashTest, TheNextRunSendsACrashOnce) {
        const Optional<int> exitCode = CrashAChild("fault");
        ASSERT_TRUE(exitCode.has_value());
        ASSERT_EQ(Reports().size(), 1u);
        const String report = Reports()[0].View().data();
        const StringView name = PathFilename(report);

        const Vector<String> records = SendByTheNextRun();
        ASSERT_EQ(records.size(), 1u);
        const StringView record(records[0]);
#if defined(SDL_PLATFORM_WINDOWS)
        EXPECT_TRUE(Holds(record, "\"kind\":\"exception\"")) << records[0].c_str();
#else
        EXPECT_TRUE(Holds(record, "\"kind\":\"signal\"")) << records[0].c_str();
        EXPECT_TRUE(Holds(record, "\"reason\":\"SIGSEGV\"")) << records[0].c_str();
#endif
        // The record names the run that crashed, which the name of its file holds
        EXPECT_TRUE(Holds(record, Format("\"stream\":\"{}\"", name.substr(name.find('-') + 1, 32)))) << records[0].c_str();
        EXPECT_TRUE(Holds(record, "[Info] the line before the crash")) << records[0].c_str();
        EXPECT_TRUE(Holds(record, "\"appVersion\":\"1.2.3\"")) << records[0].c_str();
        EXPECT_TRUE(Reports().empty());
        EXPECT_TRUE(SendByTheNextRun().empty());
    }

    TEST_F(TelemetryCrashTest, AFailedAssertionLeavesAReportASite) {
        Telemetry telemetry;
        OpenGranted(telemetry);
        {
            const AssertBridge::Capture capture;
            AssertEvent::Emit("/build/machine/src/Modules/Thing.cpp", 12, "count > 0", nullptr, AssertType::Expect);
            EXPECT_TRUE(Reports().empty()) << "an EXPECT is no failure to report";
            for (int i = 0; i < 2; ++i) {
                AssertEvent::Emit("/build/machine/src/Modules/Thing.cpp", 12, "count > 0", "two\nlines", AssertType::Assert);
            }
        }
        ASSERT_EQ(Reports().size(), 1u);
        const String report = ReadFile(Reports()[0]);
        EXPECT_TRUE(Holds(report, "kind: assert\nreason: src/Modules/Thing.cpp:12: count > 0: two lines\n")) << report.c_str();
        EXPECT_FALSE(Holds(report, "\nstack:\nlog:\n")) << report.c_str();
    }

    TEST_F(TelemetryCrashTest, ARunReportsOnlySoManyAssertSites) {
        Telemetry telemetry;
        OpenGranted(telemetry);
        const AssertBridge::Capture capture;
        AssertEvent::Emit("Thing.cpp", 1, nullptr, "broken", AssertType::FatalError);
        ASSERT_EQ(Reports().size(), 1u);
        EXPECT_TRUE(Holds(ReadFile(Reports()[0]), "kind: fatal\nreason: Thing.cpp:1: broken\n"));
        for (int line = 2; line < 20; ++line) {
            AssertEvent::Emit("Thing.cpp", line, "ok", nullptr, AssertType::Assert);
        }
        EXPECT_EQ(Reports().size(), TelemetryAssertSites::kMaxSites);

        // The run's share stays taken when the handler is installed again
        telemetry.SetConsent(TelemetryConsent::Denied);
        telemetry.SetConsent(TelemetryConsent::Granted);
        AssertEvent::Emit("Thing.cpp", 100, "ok", nullptr, AssertType::Assert);
        EXPECT_TRUE(Reports().empty());
    }

    TEST_F(TelemetryCrashTest, AReportIsCutToOnePieceAndTellsNoHomeFolderOrToken) {
        constexpr TelemetryLimits kSmallPieces{.pieceBytes = 1024};
        int64_t started = 0;
        {
            Telemetry telemetry;
            OpenGranted(telemetry);
            started = telemetry.GetStartedUnixSeconds();
        }
        const char* home = SDL_GetUserFolder(SDL_FOLDER_HOME);
        ASSERT_NE(home, nullptr);
        String report = Format("kind: signal\nreason: SIGABRT\nstack:\n0 {}game 0x1\nlog:\n", home);
        for (int i = 0; i < 40; ++i) {
            AppendFormat(report, "[Info] log line number {}\n", i);
        }
        report += "[Info] GET /room?token=s3cret&seat=1\n";
        report += "[Info] BAGI_MCP_TOKEN=s3cret controlToken=s3cret\n[Info] the last";  // cut short, as a crash may leave it
        const Path channel = _save / TelemetrySpool::kFolderName;
        const String stream(32, 'a');
        WriteFile(channel / StringView(Format("{:012}-{}-{:010}.crash", started - 2, stream, 0)), report);
        WriteFile(channel / StringView(Format("{:012}-{}-{:010}.crash", started - 1, stream, 0)), "not a report");

        Telemetry telemetry;
        telemetry.Open(MakeTelemetryOptions(_clock, kSmallPieces, _save));
        ASSERT_EQ(telemetry.GetSealedPieces().size(), 1u);
        const String& bytes = telemetry.GetSealedPieces()[0].bytes;
        EXPECT_LE(bytes.size(), kSmallPieces.pieceBytes);
        EXPECT_TRUE(Holds(bytes, "token=***&seat=1\",\"[Info] BAGI_MCP_TOKEN=*** controlToken=***\",\"[Info] the last\"]")) << bytes.c_str();
        EXPECT_FALSE(Holds(bytes, "s3cret")) << bytes.c_str();
        EXPECT_FALSE(Holds(bytes, "log line number 0\"")) << bytes.c_str();
        // The separator after the folder stays as the system writes it, a backslash escaped in the JSON
        const StringView separator = StringView(home).ends_with('\\') ? "\\\\" : "/";
        EXPECT_TRUE(Holds(bytes, Format("\"stack\":[\"0 ~{}game 0x1\"]", separator))) << bytes.c_str();
        EXPECT_EQ(telemetry.GetDroppedCount(), 0u);
        EXPECT_TRUE(Reports().empty()) << "the text that is no report goes too";
    }

    // A line and an assertion's reason are cut at a fixed length, which may fall inside a path of the home folder
    TEST_F(TelemetryCrashTest, ATextCutInsideTheHomeFolderTellsNoneOfIt) {
        const auto crash = ParseTelemetryCrashReport("kind: assert\nreason: no file /Users/some\nlog:\nopen /Users/somebody/save\nopen /Users/s\nopen /Users/", "/Users/somebody/");
        ASSERT_TRUE(crash.has_value());
        EXPECT_EQ(StringView(crash->reason), "no file ~");
        ASSERT_EQ(crash->log.size(), 3u);
        EXPECT_EQ(StringView(crash->log[0]), "open ~/save");
        EXPECT_EQ(StringView(crash->log[1]), "open ~");
        EXPECT_EQ(StringView(crash->log[2]), "open /Users/") << "the folder above names nobody";

        const auto windows = ParseTelemetryCrashReport("kind: assert\nreason: C:/Users/Some\nlog:\nC:\\Users\\Some", "C:\\Users\\Somebody");
        ASSERT_TRUE(windows.has_value());
        EXPECT_EQ(StringView(windows->reason), "~");
        EXPECT_EQ(StringView(windows->log[0]), "~");
    }

    TEST_F(TelemetryCrashTest, ACrashWhosePieceCannotBeWrittenIsSentOnceByALaterRun) {
        const Path channel = _save / TelemetrySpool::kFolderName;
        const String crashed(32, 'a');
        {
            Telemetry telemetry;
            OpenGranted(telemetry);
            telemetry.Close();
            // A folder where the run's first piece would be: its write fails, on every system
            const Path piece = channel / StringView(Format("{:012}-{}-{:010}.jsonl", telemetry.GetStartedUnixSeconds(), telemetry.GetStreamId(), 0));
            ASSERT_TRUE(CreateDirectories(piece).has_value());
            WriteFile(channel / StringView(Format("{:012}-{}-{:010}.crash", telemetry.GetStartedUnixSeconds() - 1, crashed, 0)), "kind: signal\nreason: SIGSEGV\n");

            telemetry.Open(MakeTelemetryOptions(_clock, {}, _save));
            FakeTelemetryTransport& fake = SetFakeTransport(telemetry);
            telemetry.Update(_clock.now);
            telemetry.Update(_clock.now);
            EXPECT_TRUE(fake.posts.empty()) << "what stays on the disk as a report is not sent from memory";
            EXPECT_EQ(telemetry.GetDroppedCount(), 0u);
            EXPECT_EQ(Reports().size(), 1u);
        }
        EXPECT_EQ(SendByTheNextRun().size(), 1u);
        EXPECT_TRUE(Reports().empty());
        EXPECT_TRUE(SendByTheNextRun().empty());
    }

    // The shape the script "bagi-web-crash" of web/shell.html writes: no file name says which run it was of
    TEST_F(TelemetryCrashTest, APagesReportNamesItsRunInTheText) {
        const auto crash = ParseTelemetryCrashReport("kind: abort\nreason: stop\nstream: feed\nstarted: 1700000000\nimage: engine 0123456\nstack:\n    at f\nlog:\nstarted: 1", {});
        ASSERT_TRUE(crash.has_value());
        EXPECT_EQ(StringView(crash->stream), "feed");
        EXPECT_EQ(crash->started, 1700000000);
        EXPECT_EQ(StringView(crash->image), "engine 0123456");
        ASSERT_EQ(crash->stack.size(), 1u);
        ASSERT_EQ(crash->log.size(), 1u);
        EXPECT_EQ(StringView(crash->log[0]), "started: 1");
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
