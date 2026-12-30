#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/Wait.h>
#include <Widgets/Export/Device/ExportDeviceRun.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kSerial = "R5CX1234";
        constexpr StringView kStartLine = "I/Bagi    ( 4242): [INF] [12:00:00.000] Run mode: Play\n";
        constexpr StringView kReportLine = "I/Bagi    ( 4242): [INF] [12:00:05.000] FrameReport: {\"frames\":180,\"gpuFrames\":180,\"cpuMs\":{\"p50\":4.000,\"p95\":6.000},"
                                           "\"gpuMs\":{\"p50\":7.000,\"p95\":9.000},\"frameMs\":{\"p50\":20.000,\"p95\":33.000},\"drawCalls\":{\"p50\":12.000,\"p95\":14.000},"
                                           "\"triangles\":{\"p50\":900.000,\"p95\":950.000}}\n";

        /// A PNG signature and bytes a text would end at
        String Picture() {
            return String("\x89PNG\r\n\x1a\n\0\0\0\rIHDR\0\xff", 18);
        }

        /// A stand-in `adb` of one device, scripted
        struct FakePhone {
            ExportStoredRunner Runner() {
                return [this](Span<const StringView> argv, const ToolRunLimits& limits) -> std::expected<ToolResult, String> { return Answer(argv, limits); };
            }

            std::expected<ToolResult, String> Answer(Span<const StringView> argv, const ToolRunLimits& limits) {
                String line;
                for (size_t index = 1; index < argv.size(); ++index) {
                    line += Format("{}{}", line.empty() ? "" : " ", argv[index]);
                }
                asked.push_back(line);
                if (hang && line.find(hang) != String::npos) {
                    hanging.store(true);
                    EXPECT_TRUE(WaitUntil([&limits] { return limits.cancel != nullptr && limits.cancel->load(); }));
                    return std::unexpected(String("adb was cancelled and stopped"));
                }
                if (line == "devices -l") {
                    return ToolResult{0, list, {}};
                }
                if (line.find(" install ") != String::npos) {
                    return ToolResult{installExit, installSaid, {}};
                }
                if (line.find("getprop") != String::npos) {
                    return ToolResult{0, qemu, {}};
                }
                if (line.find("am start") != String::npos) {
                    return ToolResult{0, startSaid, {}};
                }
                if (line.find("pidof") != String::npos) {
                    return ToolResult{alive ? 0 : 1, alive ? "4242\n" : "", {}};
                }
                if (line.find("logcat -d") != String::npos) {
                    const size_t at = std::min(looks++, logs.size() - 1);
                    if (logs[at].size() > limits.maxOutputBytes) {
                        return std::unexpected(String("adb wrote more than it may and was stopped"));
                    }
                    return ToolResult{0, logs[at], {}};
                }
                if (line.find("screencap") != String::npos) {
                    return ToolResult{0, picture, {}};
                }
                return ToolResult{};
            }

            bool Asked(StringView part) const {
                return eastl::any_of(asked.begin(), asked.end(), [part](const String& line) { return line.find(part.data(), 0, part.size()) != String::npos; });
            }

            String list = Format("List of devices attached\n{} device model:SM_A5560\n", kSerial);
            String qemu = "\n";
            String installSaid = "Performing Streamed Install\nSuccess\n";
            int installExit = 0;
            String startSaid = "Starting: Intent { cmp=dev.bagi.mygame/dev.bagi.engine.BagiActivity (has extras) }\n";
            /// What each look at the log finds, the last for good
            Vector<String> logs = {String(kStartLine), Format("{}{}", kStartLine, kReportLine)};
            bool alive = true;
            String picture = Picture();
            /// The command that runs until it is cancelled, by a part of its line
            const char* hang = nullptr;
            std::atomic<bool> hanging{false};
            size_t looks = 0;
            Vector<String> asked;
        };

        /// The report of a run, read
        class Report {
        public:
            explicit Report(const String& text) {
                EXPECT_TRUE(_tape.Parse(text)) << text.c_str();
            }

            JsonView Root() const {
                return JsonView(_tape, 0);
            }

            String Text(StringView key) const {
                return GetParamString(Root(), key).value_or(String());
            }

            bool Has(StringView key) const {
                return FindParam(Root(), key).has_value();
            }

            size_t Count(StringView key) const {
                size_t count = 0;
                if (const Optional<JsonView> list = FindParam(Root(), key)) {
                    for ([[maybe_unused]] const JsonView item : list->Items()) {
                        ++count;
                    }
                }
                return count;
            }

        private:
            JsonTape _tape;
        };

        class ExportDeviceRunTest : public ::testing::Test {
        protected:
            ExportDeviceRunTest() {
                _request.adb = "/sdk/adb";
                _request.apk = "/dist/My Game.apk";
                _request.package = "dev.bagi.mygame";
                _request.screenshot = _folder.PathOf("shot.png");
                _request.pollMs = 0;
            }

            /// Runs the request on the phone; the exit code
            int Run() {
                auto log = File::Open(_folder.PathOf("device.log"), FileMode::Write);
                EXPECT_TRUE(log.has_value());
                const ExportStoredRunner runner = _phone.Runner();
                _report.clear();
                return RunExportDevice(_request, *log, runner, _cancel, _report);
            }

            TestTempFolder _folder{"export_device"};
            ExportDeviceRunRequest _request;
            FakePhone _phone;
            std::atomic<bool> _cancel{false};
            String _report;
        };

    }  // namespace

    TEST_F(ExportDeviceRunTest, ARunInstallsStartsAndAnswersTheFramesAndThePictureOfAPhone) {
        ASSERT_EQ(Run(), 0) << _report.c_str();

        EXPECT_TRUE(_phone.Asked("-s R5CX1234 install -r -d /dist/My Game.apk"));
        EXPECT_TRUE(_phone.Asked("shell am start -n dev.bagi.mygame/dev.bagi.engine.BagiActivity --ei dev.bagi.frameReport 180"));
        EXPECT_FALSE(_phone.Asked("uninstall"));

        const Report report(_report);
        EXPECT_EQ(report.Text("serial"), String(kSerial.data(), kSerial.size()));
        EXPECT_EQ(report.Text("model"), "SM_A5560");
        EXPECT_EQ(GetParamBool(report.Root(), "emulator"), Optional<bool>(false));
        EXPECT_FALSE(report.Has("note"));
        EXPECT_FALSE(report.Has("error"));
        EXPECT_EQ(GetParamInt(report.Root(), "frames"), Optional<int64_t>(180));
        EXPECT_EQ(GetParamNumber(report.Root(), "fps"), Optional<double>(50.0));
        EXPECT_EQ(GetParamNumber(Require(FindParam(report.Root(), "frameMs")), "p95"), Optional<double>(33.0));
        EXPECT_EQ(GetParamNumber(Require(FindParam(report.Root(), "gpuMs")), "p50"), Optional<double>(7.0));
        EXPECT_FALSE(report.Has("gpuNote"));
        EXPECT_EQ(report.Count("errors"), 0u);
        EXPECT_EQ(report.Text("screenshot"), _request.screenshot);
        const Vector<uint8_t> written = ReadFileBytes(Path(StringView(_request.screenshot)));
        EXPECT_EQ(String(reinterpret_cast<const char*>(written.data()), written.size()), Picture());
    }

    TEST_F(ExportDeviceRunTest, AnEmulatorIsMarkedAndAGpuTimeItHasNotIsSaid) {
        _phone.list = "List of devices attached\n192.168.1.5:5555 device model:sdk_gphone64_arm64\n";
        _phone.qemu = "1\n";
        const String noGpu = "I/Bagi    ( 4242): FrameReport: {\"frames\":180,\"gpuFrames\":0,\"cpuMs\":{\"p50\":4,\"p95\":6},\"gpuMs\":null,\"frameMs\":{\"p50\":16,\"p95\":17},"
                             "\"drawCalls\":{\"p50\":1,\"p95\":1},\"triangles\":{\"p50\":2,\"p95\":2}}\n";
        _phone.logs = {noGpu};
        // Some devices write a warning before the picture
        _phone.picture = Format("[Warning] Multiple displays were found\n{}", Picture());

        ASSERT_EQ(Run(), 0) << _report.c_str();
        const Report report(_report);
        EXPECT_EQ(GetParamBool(report.Root(), "emulator"), Optional<bool>(true));
        EXPECT_FALSE(report.Text("note").empty());
        EXPECT_TRUE(Require(FindParam(report.Root(), "gpuMs")).IsNull());
        EXPECT_NE(report.Text("gpuNote").find("not measured"), String::npos);
        EXPECT_EQ(ReadFileBytes(Path(StringView(_request.screenshot))).size(), Picture().size());
    }

    TEST_F(ExportDeviceRunTest, TheDeviceIsOneThatAdbNamesAndIsReady) {
        const auto refused = [this](StringView part) {
            EXPECT_EQ(Run(), 1);
            const String error = Report(_report).Text("error");
            EXPECT_NE(error.find(part.data(), 0, part.size()), String::npos) << error.c_str();
            EXPECT_FALSE(_phone.Asked("install"));
        };
        _phone.list = "List of devices attached\nfirst device\nsecond device\nthird unauthorized\n";
        refused("several devices are ready (first, second)");
        _request.serial = "other; reboot";
        refused("no device 'other; reboot' is connected: adb names first, second, third");
        _request.serial = "third";
        refused("third is unauthorized");
        _request.serial.clear();
        _phone.list = "List of devices attached\nthird unauthorized\n";
        refused("no device is ready: third is unauthorized");
        _phone.list = "List of devices attached\n";
        refused("no device or emulator");

        // Named, one of several is taken
        _phone.list = "List of devices attached\nfirst device\nsecond device\n";
        _request.serial = "second";
        EXPECT_EQ(Run(), 0) << _report.c_str();
        EXPECT_TRUE(_phone.Asked("-s second install"));
    }

    TEST_F(ExportDeviceRunTest, APackageNameAShellWouldReadIsRefusedBeforeAdbRuns) {
        _request.package = "dev.bagi.game;reboot";
        EXPECT_EQ(Run(), 1);
        EXPECT_TRUE(_phone.asked.empty());
    }

    TEST_F(ExportDeviceRunTest, AnInstallTheDeviceRefusesIsQuotedWithWhatToDo) {
        _phone.installExit = 1;
        _phone.installSaid = "adb: failed to install My Game.apk: Failure [INSTALL_FAILED_UPDATE_INCOMPATIBLE: signatures do not match]\n";
        ASSERT_EQ(Run(), 1);
        const String error = Report(_report).Text("error");
        EXPECT_NE(error.find("INSTALL_FAILED_UPDATE_INCOMPATIBLE"), String::npos) << error.c_str();
        EXPECT_NE(error.find("uninstall it there by hand"), String::npos) << error.c_str();
        EXPECT_FALSE(_phone.Asked("am start"));
        EXPECT_FALSE(_phone.Asked("shell pm"));
        EXPECT_FALSE(_phone.Asked("screencap"));
    }

    TEST_F(ExportDeviceRunTest, ACrashEndsTheRunAndKeepsItsLinesAndAPictureOfTheScreen) {
        _phone.logs = {Format("{}"
                              "E/AndroidRuntime( 9999): FATAL EXCEPTION: main\n"
                              "E/AndroidRuntime( 9999): Process: com.other.app, PID: 9999\n",
                              kStartLine),
                       Format("{}"
                              "E/AndroidRuntime( 9999): FATAL EXCEPTION: main\n"
                              "E/AndroidRuntime( 9999): Process: com.other.app, PID: 9999\n"
                              "E/AndroidRuntime( 4242): FATAL EXCEPTION: SDLThread\n"
                              "E/AndroidRuntime( 4242): Process: dev.bagi.mygame, PID: 4242\n",
                              kStartLine)};
        ASSERT_EQ(Run(), 1);
        const Report report(_report);
        EXPECT_NE(report.Text("error").find("crashed"), String::npos) << _report.c_str();
        // Another app's crash is neither this run's failure nor its error
        EXPECT_EQ(report.Count("errors"), 2u) << _report.c_str();
        EXPECT_EQ(_report.find("com.other.app"), String::npos);
        EXPECT_EQ(report.Text("screenshot"), _request.screenshot);
    }

    TEST_F(ExportDeviceRunTest, ANativeCrashAndALoaderLineOfAnotherAppAreLeftOut) {
        const String others = "F/DEBUG   ( 7001): *** *** *** *** *** *** *** ***\n"
                              "F/DEBUG   ( 7001): pid: 9999, tid: 9999, name: Thread-2  >>> com.other.app <<<\n"
                              "F/DEBUG   ( 7001): signal 11 (SIGSEGV), code 1 (SEGV_MAPERR)\n"
                              "E/linker  ( 8888): dlopen failed: library \"libother.so\" not found\n";
        // At the first look only `pidof` says which process is the app's
        _phone.logs = {others, Format("{}{}{}", kStartLine, others, kReportLine)};

        ASSERT_EQ(Run(), 0) << _report.c_str();
        const Report report(_report);
        EXPECT_EQ(report.Count("errors"), 0u) << _report.c_str();
        EXPECT_EQ(GetParamInt(report.Root(), "errorCount"), Optional<int64_t>(0));

        _phone.logs = {"E/linker  ( 4242): dlopen failed: library \"libBagiPlayer.so\" not found\n"};
        EXPECT_EQ(Run(), 1);
        EXPECT_NE(Report(_report).Text("error").find("did not load"), String::npos) << _report.c_str();

        _phone.logs = {Format("{}F/DEBUG   ( 7002): pid: 4242, tid: 4250, name: SDLThread  >>> dev.bagi.mygame <<<\n", others)};
        EXPECT_EQ(Run(), 1);
        EXPECT_NE(Report(_report).Text("error").find("native code"), String::npos) << _report.c_str();
        EXPECT_EQ(Report(_report).Count("errors"), 1u) << _report.c_str();
    }

    TEST_F(ExportDeviceRunTest, AnAppThatIsGoneOrDidNotLoadIsAFailure) {
        _phone.logs = {String(kStartLine)};
        _phone.alive = false;
        EXPECT_EQ(Run(), 1);
        EXPECT_NE(Report(_report).Text("error").find("ended without a frame report"), String::npos) << _report.c_str();

        _phone.logs = {"E/SDL     ( 4242): dlopen failed: library \"libBagiPlayer.so\" not found\n"};
        EXPECT_EQ(Run(), 1);
        EXPECT_NE(Report(_report).Text("error").find("did not load"), String::npos) << _report.c_str();

        _phone.logs = {"I/SDL/APP ( 4242): The app's content cannot be unpacked: no space\n"};
        EXPECT_EQ(Run(), 1);
        EXPECT_NE(Report(_report).Text("error").find("cannot be unpacked"), String::npos) << _report.c_str();
    }

    TEST_F(ExportDeviceRunTest, NoReportInTimeSaysWhatItMayBe) {
        _request.pollMs = 1;
        _request.timeoutMs = 20;
        _phone.logs = {"--------- beginning of main\n"};
        EXPECT_EQ(Run(), 1);
        EXPECT_NE(Report(_report).Text("error").find("did not start"), String::npos) << _report.c_str();

        _phone.logs = {String(kStartLine)};
        EXPECT_EQ(Run(), 1);
        EXPECT_NE(Report(_report).Text("error").find("older engine"), String::npos) << _report.c_str();
    }

    TEST_F(ExportDeviceRunTest, AReportLineCutShortIsRefused) {
        _phone.logs = {"I/Bagi    ( 4242): FrameReport: {\"frames\":180,\"cpuMs\":{\"p50\":4\n"};
        ASSERT_EQ(Run(), 1);
        const Report report(_report);
        EXPECT_NE(report.Text("error").find("cannot be read"), String::npos) << _report.c_str();
        EXPECT_FALSE(report.Has("frames"));
    }

    TEST_F(ExportDeviceRunTest, AFloodOfErrorsIsCountedWholeAndReportedInPart) {
        String flood(kStartLine);
        constexpr size_t kLines = 40000;
        for (size_t index = 0; index < kLines; ++index) {
            flood += "E/Bagi    ( 4242): [ERR] ";
            // Two bytes a letter, so a cut by bytes alone would split one
            for (int letter = 0; letter < 30; ++letter) {
                flood += "\xd0\xb6";
            }
            flood += "\n";
        }
        flood += "W/Bagi    ( 4242): [WRN] one warning\n";
        flood += String(kReportLine.data(), kReportLine.size());
        _phone.logs = {flood};
        ASSERT_GT(flood.size(), kDefaultToolOutputBytes);

        // Errors of the engine do not fail a run that reported
        ASSERT_EQ(Run(), 0) << _report.substr(0, 2000).c_str();
        const Report report(_report);
        EXPECT_EQ(GetParamInt(report.Root(), "errorCount"), Optional<int64_t>(kLines));
        EXPECT_LT(report.Count("errors"), 100u);
        EXPECT_EQ(report.Count("warnings"), 1u);
        EXPECT_LT(_report.size(), 32u * 1024u);
    }

    TEST_F(ExportDeviceRunTest, ACancelKillsTheToolThatRunsAndTakesNoPicture) {
        WriteFile(Path(StringView(_request.screenshot)), "of an earlier run");
        _phone.hang = "install";
        int code = 0;
        Thread worker("ExportDeviceTest", [this, &code] { code = Run(); });
        const bool hung = WaitUntil([this] { return _phone.hanging.load(); });
        _cancel.store(true);
        worker.join();
        ASSERT_TRUE(hung);

        EXPECT_EQ(code, kExportExitCancelled);
        EXPECT_FALSE(Report(_report).Has("error"));
        EXPECT_FALSE(_phone.Asked("screencap"));
        EXPECT_FALSE(IsFile(Path(StringView(_request.screenshot))));
    }

    TEST_F(ExportDeviceRunTest, TheLaunchersThreadGivesTheReportWhenItEndedAndItsEndCancelsTheRun) {
        const UniquePtr<IExportLauncher> launcher = MakeExportLauncher(kExportKillGraceMs, _phone.Runner());
        auto list = launcher->StartDeviceList(_request.adb, _folder.PathOf("list.log"));
        ASSERT_TRUE(list.has_value()) << list.error().c_str();
        Optional<int> code;
        ASSERT_TRUE(WaitUntil([&] { return (code = (*list)->Poll()).has_value(); }));
        EXPECT_EQ(*code, 0);
        const auto devices = ParseExportDeviceList((*list)->GetReport());
        ASSERT_TRUE(devices.has_value()) << devices.error().c_str();
        EXPECT_EQ(At(*devices, 0).serial, String(kSerial.data(), kSerial.size()));
        EXPECT_EQ(At(*devices, 0).model, "SM_A5560");
        EXPECT_EQ(At(*devices, 0).state, ExportAdbState::Device);

        _phone.list = "List of devices attached\n";
        auto empty = launcher->StartDeviceList(_request.adb, _folder.PathOf("list.log"));
        ASSERT_TRUE(empty.has_value()) << empty.error().c_str();
        ASSERT_TRUE(WaitUntil([&] { return (code = (*empty)->Poll()).has_value(); }));
        EXPECT_EQ(*code, 1);
        const auto none = ParseExportDeviceList((*empty)->GetReport());
        ASSERT_FALSE(none.has_value());
        EXPECT_NE(none.error().find("no device"), String::npos) << none.error().c_str();

        _phone.list = Format("List of devices attached\n{} device\n", kSerial);
        _phone.hang = "install";
        auto run = launcher->StartDeviceRun(_request, _folder.PathOf("run.log"));
        ASSERT_TRUE(run.has_value()) << run.error().c_str();
        EXPECT_TRUE(WaitUntil([this] { return _phone.hanging.load(); }));
        EXPECT_FALSE((*run)->Poll().has_value());
        EXPECT_TRUE((*run)->GetReport().empty());
        // Waited for, so the phone is asked nothing after this line
        run->reset();
        EXPECT_FALSE(_phone.Asked("am start"));
    }

}  // namespace BECore::Tests
