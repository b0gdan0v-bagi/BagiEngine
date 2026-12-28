#include <BECore/HttpTestClient.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/Wait.h>
#include <Widgets/EditorLayout/EngineTools.h>
#include <Widgets/Export/ExportLaunch.h>
#include <Widgets/Export/ExportLog.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// Short, so a stand-in that ignores its cancel does not hold the test for the editor's grace
        constexpr uint64_t kShortGraceMs = 200;

        /// Runs the stand-in script @p text with the arguments @p extra; skips the test when there is no Python
        class ExportProcessTest : public ::testing::Test {
        protected:
            UniquePtr<IExportProcess> Start(const char* text, uint64_t killGraceMs, String& error) {
                const String script = _folder.Write("stand_in.py", text);
                _launcher = MakeExportLauncher(killGraceMs);
                const Vector<String> arguments{EnginePython(), script, _folder.PathOf("marker")};
                auto started = _launcher->Start({arguments.data(), arguments.size()}, _folder.PathOf("export.log"));
                if (!started) {
                    error = started.error();
                    return nullptr;
                }
                return std::move(*started);
            }

            /// The same as a send, which takes both streams through a pipe
            UniquePtr<IExportProcess> StartSend(const char* text, uint64_t killGraceMs, String& error) {
                const String script = _folder.Write("stand_in.py", text);
                _launcher = MakeExportLauncher(killGraceMs);
                const Vector<String> arguments{EnginePython(), script, _folder.PathOf("marker")};
                auto started = _launcher->StartUpload({arguments.data(), arguments.size()}, _folder.PathOf("export.log"));
                if (!started) {
                    error = started.error();
                    return nullptr;
                }
                return std::move(*started);
            }

            /// Polls @p process to its end, as the editor's frames do
            static Optional<int> UntilEnd(IExportProcess& process) {
                Optional<int> code;
                EXPECT_TRUE(WaitUntil([&] { return (code = process.Poll()).has_value(); }));
                return code;
            }

            String Log() const {
                return ReadFile(Path(_folder.PathOf("export.log")));
            }

            bool WaitForLog(StringView part) const {
                return WaitUntil([&] { return Log().find(part.data(), 0, part.size()) != String::npos; });
            }

            TestTempFolder _folder{"export_process"};
            UniquePtr<IExportLauncher> _launcher;
        };

        /// Says it is ready, waits for its input to end and leaves with what it was told
        constexpr const char* kObedient = "import sys\n"
                                          "print('ready', flush=True)\n"
                                          "print('to stderr', file=sys.stderr, flush=True)\n"
                                          "told = sys.stdin.readline().strip()\n"
                                          "open(sys.argv[1], 'w').write(told)\n"
                                          "sys.exit(3 if told == 'cancel' else 1)\n";

        /// Writes a line of progress, waits for its marker file and answers its report
        constexpr const char* kSender = "import os, sys, time\n"
                                        "print('[1/1] My Game.zip 50%', file=sys.stderr, flush=True)\n"
                                        "while not os.path.exists(sys.argv[1]):\n"
                                        "    time.sleep(0.01)\n"
                                        "print('{\"ok\": true, \"builds\": [], \"page\": null}', flush=True)\n";

    }  // namespace

    TEST(ExportLaunchTest, APathWithSpacesIsOneArgumentAndAnEmptyFolderIsLeftToTheScript) {
        const Vector<String> arguments =
            BuildExportLaunch("python3", "/the engine/tools/export/export.py", {.executable = "/my game/bin/Game", .config = ExportConfig::Release, .outputDirectory = "/out folder"});
        const Vector<String> expected{"python3", "/the engine/tools/export/export.py", "build", "--exe", "/my game/bin/Game", "--config", "release", "--out=/out folder", "--cancel-on-stdin-close"};
        EXPECT_EQ(arguments, expected);

        const Vector<String> byDefault = BuildExportLaunch("python3", "/e/export.py", {.executable = "/g/Game"});
        const Vector<String> expectedByDefault{"python3", "/e/export.py", "build", "--exe", "/g/Game", "--config", "debug", "--cancel-on-stdin-close"};
        EXPECT_EQ(byDefault, expectedByDefault);
    }

    TEST(ExportLaunchTest, EachSceneLeftOutIsAnArgumentOfItsOwn) {
        const Vector<String> excluded{"Main Menu", "Credits"};
        const Vector<String> arguments = BuildExportLaunch("python3", "/e/export.py", {.executable = "/g/Game", .excludedScenes = {excluded.data(), excluded.size()}});
        const Vector<String> expected{"python3", "/e/export.py", "build", "--exe", "/g/Game", "--config", "debug", "--exclude-scene=Main Menu", "--exclude-scene=Credits", "--cancel-on-stdin-close"};
        EXPECT_EQ(arguments, expected);
    }

    TEST(ExportLaunchTest, AValueThatStartsWithADashStaysTheValueOfItsFlag) {
        const Vector<String> excluded{"-boss"};
        const Vector<String> arguments = BuildExportLaunch("python3", "/e/export.py", {.executable = "/g/Game", .outputDirectory = "-out", .excludedScenes = {excluded.data(), excluded.size()}});
        const Vector<String> expected{"python3", "/e/export.py", "build", "--exe", "/g/Game", "--config", "debug", "--out=-out", "--exclude-scene=-boss", "--cancel-on-stdin-close"};
        EXPECT_EQ(arguments, expected);
    }

    TEST(ExportLaunchTest, AProjectIsExportedAsAnAppOfItsOwnAndNotAsTheRunningProgram) {
        const Vector<String> arguments = BuildExportLaunch("python3", "/e/export.py", {.executable = "/g/Game", .project = "/my game", .config = ExportConfig::Release, .outputDirectory = "/out"});
        const Vector<String> expected{"python3", "/e/export.py", "build", "--project", "/my game", "--app", "--play", "--config", "release", "--out=/out", "--cancel-on-stdin-close"};
        EXPECT_EQ(arguments, expected);
    }

    TEST(ExportLaunchTest, AProjectsWebPageIsAskedForWithoutTheAppOfTheDesktop) {
        const Vector<String> arguments = BuildExportLaunch("python3", "/e/export.py", {.project = "/my game", .platform = ExportPlatform::Web});
        const Vector<String> expected{"python3", "/e/export.py", "build", "--project", "/my game", "--config", "debug", "--platform", "web", "--cancel-on-stdin-close"};
        EXPECT_EQ(arguments, expected);
    }

    TEST(ExportLaunchTest, AProjectsApkIsAskedForWithoutTheAppOfTheDesktop) {
        const Vector<String> arguments = BuildExportLaunch("python3", "/e/export.py", {.project = "/my game", .config = ExportConfig::Release, .platform = ExportPlatform::Android});
        const Vector<String> expected{"python3", "/e/export.py", "build", "--project", "/my game", "--config", "release", "--platform", "android", "--cancel-on-stdin-close"};
        EXPECT_EQ(arguments, expected);
    }

    TEST(ExportLaunchTest, RunAndServeNameThePackageFolderAndAWebExportItsPlatform) {
        const Vector<String> expected{"python3", "/e/export.py", "run", "--dir", "/my game/dist"};
        EXPECT_EQ(BuildPackageRunLaunch("python3", "/e/export.py", "/my game/dist"), expected);

        const Vector<String> serve{"python3", "/e/export.py", "serve", "--dir", "/my game/dist", "--open", "--cancel-on-stdin-close"};
        EXPECT_EQ(BuildPackageServeLaunch("python3", "/e/export.py", "/my game/dist"), serve);

        const Vector<String> web = BuildExportLaunch("python3", "/e/export.py", {.executable = "/g/Game", .platform = ExportPlatform::Web});
        const Vector<String> expectedWeb{"python3", "/e/export.py", "build", "--exe", "/g/Game", "--config", "debug", "--platform", "web", "--cancel-on-stdin-close"};
        EXPECT_EQ(web, expectedWeb);
    }

    TEST(ExportLaunchTest, TheExecutableIsMadeAbsoluteAndAPathThatIsNoFileIsRefused) {
        const TestTempFolder folder("export_exe");
        const String program = folder.Write("Game", "x");

        const auto found = ResolveExportExecutable(program);
        ASSERT_TRUE(found.has_value()) << found.error().c_str();
        EXPECT_EQ(*found, program);

        EXPECT_FALSE(ResolveExportExecutable("").has_value());
        EXPECT_FALSE(ResolveExportExecutable(folder.PathOf("Missing")).has_value());
        EXPECT_FALSE(ResolveExportExecutable(folder.PathOf(".")).has_value());
        // A bare name found on PATH is no file of the working folder
        const auto bare = ResolveExportExecutable("no_such_program_of_the_export_test");
        ASSERT_FALSE(bare.has_value());
        EXPECT_NE(bare.error().find("no_such_program_of_the_export_test"), String::npos) << bare.error().c_str();
    }

    TEST(ExportLaunchTest, ThePageServerAnswersOnTheAddressItWritesAndEndsWhenCancelled) {
        const TestTempFolder folder("export_serve");
        folder.Write("page/index.html", "<p>the page</p>");
        const UniquePtr<IExportLauncher> launcher = MakeExportLauncher();
        const String logPath = folder.PathOf("serve.log");

        const auto server = launcher->StartPageServer(folder.PathOf("page"), logPath);
        ASSERT_TRUE(server.has_value()) << server.error().c_str();

        ExportLog log;
        log.Follow(logPath);
        log.Read();
        constexpr StringView kAddress = "http://127.0.0.1:";
        const StringView url = log.GetServeUrl();
        ASSERT_TRUE(url.starts_with(kAddress)) << ReadFile(Path(logPath)).c_str();
        uint16_t port = 0;
        for (const char digit : url.substr(kAddress.size(), url.size() - kAddress.size() - 1)) {
            port = static_cast<uint16_t>(port * 10 + (digit - '0'));
        }
        Socket client = ConnectLocal(port);
        ASSERT_TRUE(client.SendAll(BytesOfText(Format("GET / HTTP/1.1\r\nHost: 127.0.0.1:{}\r\n\r\n", port))));
        const String answer = ReadToEnd(client);
        EXPECT_NE(answer.find("<p>the page</p>"), String::npos) << answer.c_str();
        EXPECT_FALSE((*server)->Poll().has_value());

        (*server)->Cancel();
        const Optional<int> code = (*server)->Poll();
        ASSERT_TRUE(code.has_value());
        EXPECT_EQ(*code, kExportExitCancelled);
    }

    TEST(ExportLaunchTest, APageServerThatCannotListenSaysWhyInItsLogAndHasEnded) {
        const TestTempFolder folder("export_serve_none");
        const UniquePtr<IExportLauncher> launcher = MakeExportLauncher();
        const String logPath = folder.PathOf("serve.log");

        const auto server = launcher->StartPageServer(folder.PathOf("no page"), logPath);
        ASSERT_TRUE(server.has_value()) << server.error().c_str();

        const Optional<int> code = (*server)->Poll();
        ASSERT_TRUE(code.has_value());
        EXPECT_EQ(*code, 1);
        ExportLog log;
        log.Follow(logPath);
        log.Read();
        EXPECT_NE(log.GetFailure().find("no page"), StringView::npos) << ReadFile(Path(logPath)).c_str();
    }

    TEST_F(ExportProcessTest, BothStreamsReachTheLogAndACancelIsToldOnTheInput) {
        String error;
        const UniquePtr<IExportProcess> process = Start(kObedient, kExportKillGraceMs, error);
        if (!process) {
            GTEST_SKIP() << "no " << EnginePython().c_str() << " to run: " << error.c_str();
        }
        ASSERT_TRUE(WaitForLog("to stderr")) << Log().c_str();
        EXPECT_NE(Log().find("ready"), String::npos);
        EXPECT_FALSE(process->Poll().has_value());

        process->Cancel();
        Optional<int> code;
        ASSERT_TRUE(WaitUntil([&] { return (code = process->Poll()).has_value(); }));
        EXPECT_EQ(*code, kExportExitCancelled);
        EXPECT_EQ(ReadFile(Path(_folder.PathOf("marker"))), "cancel");
    }

    TEST_F(ExportProcessTest, DestroyingARunningProcessCancelsIt) {
        String error;
        UniquePtr<IExportProcess> process = Start(kObedient, kExportKillGraceMs, error);
        if (!process) {
            GTEST_SKIP() << "no " << EnginePython().c_str() << " to run: " << error.c_str();
        }
        ASSERT_TRUE(WaitForLog("ready")) << Log().c_str();
        process.reset();
        const Path marker(_folder.PathOf("marker"));
        EXPECT_TRUE(WaitUntil([&] { return PathExists(marker) && ReadFile(marker) == "cancel"; }));
    }

    TEST_F(ExportProcessTest, AProcessThatIgnoresItsCancelIsKilledAfterTheGrace) {
        String error;
        const UniquePtr<IExportProcess> process = Start("import time\nprint('ready', flush=True)\ntime.sleep(600)\n", kShortGraceMs, error);
        if (!process) {
            GTEST_SKIP() << "no " << EnginePython().c_str() << " to run: " << error.c_str();
        }
        ASSERT_TRUE(WaitForLog("ready")) << Log().c_str();
        process->Cancel();
        Optional<int> code;
        ASSERT_TRUE(WaitUntil([&] { return (code = process->Poll()).has_value(); }));
        EXPECT_NE(*code, 0);
    }

    TEST_F(ExportProcessTest, ASendWritesItsLinesWhileItRunsAndKeepsItsReportOutOfTheLog) {
        String error;
        const UniquePtr<IExportProcess> send = StartSend(kSender, kShortGraceMs, error);
        if (!send) {
            GTEST_SKIP() << "no " << EnginePython().c_str() << " to run: " << error.c_str();
        }
        // The lines reach the file as the process is polled
        ASSERT_TRUE(WaitUntil([&] { return !send->Poll() && Log().find("My Game.zip 50%") != String::npos; })) << Log().c_str();
        EXPECT_TRUE(send->GetReport().empty());

        _folder.Write("marker", "");
        EXPECT_EQ(UntilEnd(*send), Optional<int>(0));
        EXPECT_EQ(String(send->GetReport()), R"({"ok": true, "builds": [], "page": null})");
        EXPECT_EQ(Log(), "[1/1] My Game.zip 50%\n");
    }

    TEST_F(ExportProcessTest, ASendThatEndsWithNoReportLeavesItsReasonLastInTheLog) {
        String error;
        const UniquePtr<IExportProcess> send = StartSend("import sys\nsys.stderr.write('bagi-ci: not set up')\nsys.exit(2)\n", kShortGraceMs, error);
        if (!send) {
            GTEST_SKIP() << "no " << EnginePython().c_str() << " to run: " << error.c_str();
        }
        EXPECT_EQ(UntilEnd(*send), Optional<int>(2));
        EXPECT_TRUE(send->GetReport().empty());
        EXPECT_EQ(Log(), "bagi-ci: not set up\n");
    }

#if !defined(_WIN32)
    TEST_F(ExportProcessTest, ACancelledSendIsAskedToStopAndStillGivesItsReport) {
        String error;
        const UniquePtr<IExportProcess> send = StartSend("import signal, sys, time\n"
                                                         "def stop(*_):\n"
                                                         "    print('{\"ok\": false, \"error\": \"stopped\", \"builds\": [], \"page\": null}', flush=True)\n"
                                                         "    sys.exit(1)\n"
                                                         "signal.signal(signal.SIGTERM, stop)\n"
                                                         "print('ready', file=sys.stderr, flush=True)\n"
                                                         "time.sleep(600)\n",
                                                         kExportKillGraceMs, error);
        if (!send) {
            GTEST_SKIP() << "no " << EnginePython().c_str() << " to run: " << error.c_str();
        }
        ASSERT_TRUE(WaitUntil([&] { return !send->Poll() && Log().find("ready") != String::npos; })) << Log().c_str();
        send->Cancel();
        EXPECT_EQ(UntilEnd(*send), Optional<int>(1));
        EXPECT_NE(send->GetReport().find("stopped"), StringView::npos) << Log().c_str();
    }

    TEST_F(ExportProcessTest, ASendThatIgnoresTheRequestToStopIsKilledAfterTheGrace) {
        String error;
        const UniquePtr<IExportProcess> send = StartSend("import signal, sys, time\n"
                                                         "signal.signal(signal.SIGTERM, signal.SIG_IGN)\n"
                                                         "print('ready', file=sys.stderr, flush=True)\n"
                                                         "time.sleep(600)\n",
                                                         kShortGraceMs, error);
        if (!send) {
            GTEST_SKIP() << "no " << EnginePython().c_str() << " to run: " << error.c_str();
        }
        ASSERT_TRUE(WaitUntil([&] { return !send->Poll() && Log().find("ready") != String::npos; })) << Log().c_str();
        send->Cancel();
        const Optional<int> code = UntilEnd(*send);
        ASSERT_TRUE(code.has_value());
        EXPECT_NE(*code, 0);
    }
#endif

}  // namespace BECore::Tests
