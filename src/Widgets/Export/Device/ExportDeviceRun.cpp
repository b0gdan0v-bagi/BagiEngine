#include "ExportDeviceRun.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/Profiler/FrameStats/FrameReport.h>
#include <BECore/Text/Utf8.h>
#include <BECore/Utils/AsciiText.h>
#include <EASTL/algorithm.h>
#include <SDL3/SDL_timer.h>
#include <Widgets/Export/ExportAndroidProject.h>
#include <cmath>

namespace BECore {

    namespace {

        constexpr StringView kActivity = "dev.bagi.engine.BagiActivity";
        constexpr StringView kStartMark = "Run mode: ";
        constexpr StringView kJavaCrashMark = "FATAL EXCEPTION";
        constexpr StringView kProcessMark = "Process: ";
        constexpr StringView kRuntimeTag = "AndroidRuntime";
        constexpr StringView kEngineTag = "Bagi";
        /// Of the dynamic loader of any process
        constexpr StringView kLinkerTag = "linker";
        /// Of the process that writes the tombstone of a native crash, not of the one that crashed
        constexpr StringView kTombstoneTag = "DEBUG";
        /// Before the name of the crashed process in a tombstone
        constexpr StringView kTombstoneNameMark = ">>> ";
        constexpr StringView kLibraryMarks[] = {"dlopen failed", "UnsatisfiedLinkError"};
        /// The start-up failures `src/main.cpp` logs before the loggers exist, through SDL
        constexpr StringView kStartFailureMarks[] = {"The app's storage", "The app's content"};
        constexpr StringView kPngSignature = "\x89PNG\r\n\x1a\n";
        constexpr StringView kEmulatorProperties[] = {"ro.boot.qemu", "ro.kernel.qemu"};
        constexpr StringView kEmulatorNote = "an emulator: its frame times do not stand for a phone's";
        constexpr StringView kGpuNote = "not measured: the renderer of this device gives no GPU time";

        constexpr uint32_t kStepCount = 4;
        /// An APK with a large project goes over USB slower than a tool is given by default
        constexpr uint32_t kInstallTimeoutMs = 10 * 60 * 1000;
        /// The buffers of `logcat` are megabytes on a device set so, and an app may fill them with one error a frame
        constexpr size_t kMaxLogcatBytes = 32 * 1024 * 1024;
        constexpr size_t kMaxPictureBytes = 64 * 1024 * 1024;
        constexpr uint32_t kCancelSliceMs = 10;
        constexpr size_t kMaxReportedLines = 20;
        constexpr size_t kMaxReportedLineBytes = 400;
        constexpr double kMillisecondsPerSecond = 1000.0;

        struct InstallAdvice {
            StringView code;
            StringView advice;
        };

        constexpr InstallAdvice kInstallAdvice[] = {
            {"INSTALL_FAILED_UPDATE_INCOMPATIBLE",
             "an app of this package signed with another key is on the device: uninstall it there by hand (what it saved goes with it), or give the project another package in android/app.json"},
            {"INSTALL_FAILED_VERSION_DOWNGRADE", "the device has a newer version: raise versionCode in android/app.json"},
            {"INSTALL_FAILED_INSUFFICIENT_STORAGE", "free some space on the device"},
            {"INSTALL_FAILED_USER_RESTRICTED", "allow installing over USB in the developer options and answer the question on the device"},
            {"INSTALL_FAILED_NO_MATCHING_ABIS", "the APK is made for another processor: take an arm64 device or emulator"},
            {"INSTALL_FAILED_OLDER_SDK", "the Android of the device is older than the app needs"},
        };

        /// What several lines of a log said, the first of them kept
        struct ReportedLines {
            void Add(StringView line) {
                ++count;
                if (lines.size() == kMaxReportedLines) {
                    return;
                }
                // Never half of a character: the line goes into JSON
                const StringView kept = Utf8::CutToBytes(line, kMaxReportedLineBytes);
                lines.emplace_back(kept.data(), kept.size());
            }

            Vector<String> lines;
            size_t count = 0;
        };

        /// A line of `logcat -v brief`: `I/Bagi    ( 1234): message`
        struct LogLine {
            char priority = 0;
            StringView tag;
            StringView pid;
            StringView message;
        };

        Optional<LogLine> ParseLogLine(StringView line) {
            if (line.size() < 2 || line[1] != '/') {
                return std::nullopt;
            }
            const size_t open = line.find('(');
            const size_t close = open == StringView::npos ? StringView::npos : line.find("):", open);
            if (close == StringView::npos) {
                return std::nullopt;
            }
            LogLine parsed;
            parsed.priority = line[0];
            parsed.tag = AsciiText::TrimWhitespace(line.substr(2, open - 2));
            parsed.pid = AsciiText::TrimWhitespace(line.substr(open + 1, close - open - 1));
            parsed.message = AsciiText::TrimWhitespace(line.substr(close + 2));
            return parsed;
        }

        bool HoldsAny(StringView text, Span<const StringView> marks) {
            return eastl::any_of(marks.begin(), marks.end(), [text](StringView mark) { return text.find(mark) != StringView::npos; });
        }

        /// What the log of the device says of the run so far
        struct LogVerdict {
            bool started = false;
            /// The JSON of the frame report
            Optional<String> report;
            /// Why the app did not get through
            Optional<String> failure;
            ReportedLines errors;
            ReportedLines warnings;
        };

        bool HoldsPid(const Vector<String>& pids, StringView pid) {
            return eastl::any_of(pids.begin(), pids.end(), [pid](const String& held) { return StringView(held.data(), held.size()) == pid; });
        }

        void AddPid(Vector<String>& pids, StringView pid) {
            if (!pid.empty() && !HoldsPid(pids, pid)) {
                pids.emplace_back(pid.data(), pid.size());
            }
        }

        /**
         * The processes that report a crash of another app than @p package: a device logs those of every app. Adds to @p appPids the
         * processes the log shows to be the app's
         */
        Vector<StringView> ReadProcesses(StringView text, StringView package, StringView nativeCrashMark, Vector<String>& appPids) {
            Vector<StringView> foreign;
            for (const StringView raw : StringUtils::Split(text, '\n')) {
                const Optional<LogLine> line = ParseLogLine(raw);
                if (!line) {
                    continue;
                }
                if (line->tag == kEngineTag) {
                    AddPid(appPids, line->pid);
                } else if (line->tag == kRuntimeTag && line->message.starts_with(kProcessMark)) {
                    const StringView rest = line->message.substr(kProcessMark.size());
                    if (rest.substr(0, rest.find(',')) == package) {
                        AddPid(appPids, line->pid);
                    } else {
                        foreign.push_back(line->pid);
                    }
                } else if (line->tag == kTombstoneTag && line->message.find(kTombstoneNameMark) != StringView::npos && line->message.find(nativeCrashMark) == StringView::npos) {
                    foreign.push_back(line->pid);
                }
            }
            return foreign;
        }

        LogVerdict JudgeLog(StringView text, StringView package, Vector<String>& appPids) {
            LogVerdict verdict;
            const String nativeCrashMark = Format("{}{} <<<", kTombstoneNameMark, package);
            const Vector<StringView> foreign = ReadProcesses(text, package, StringView(nativeCrashMark.data(), nativeCrashMark.size()), appPids);
            for (const StringView raw : StringUtils::Split(text, '\n')) {
                const Optional<LogLine> line = ParseLogLine(raw);
                if (!line || eastl::find(foreign.begin(), foreign.end(), line->pid) != foreign.end()) {
                    continue;
                }
                // With no process of the app known, its line cannot be told from another's
                if (line->tag == kLinkerTag && !appPids.empty() && !HoldsPid(appPids, line->pid)) {
                    continue;
                }
                const StringView message = line->message;
                if (line->tag == kEngineTag) {
                    verdict.started = verdict.started || message.find(kStartMark) != StringView::npos;
                    if (const size_t at = message.find(FrameReport::kLinePrefix); at != StringView::npos) {
                        const StringView json = message.substr(at + FrameReport::kLinePrefix.size());
                        verdict.report = String(json.data(), json.size());
                    }
                }
                if (!verdict.failure) {
                    if (line->tag == kRuntimeTag && message.find(kJavaCrashMark) != StringView::npos) {
                        verdict.failure = String("the app crashed: a Java exception");
                    } else if (message.find(nativeCrashMark) != StringView::npos) {
                        verdict.failure = String("the app crashed in native code");
                    } else if (HoldsAny(message, kLibraryMarks)) {
                        verdict.failure = Format("a library of the app did not load: {}", message);
                    } else if (HoldsAny(message, kStartFailureMarks)) {
                        verdict.failure = String(message.data(), message.size());
                    }
                }
                if (line->priority == 'E' || line->priority == 'F') {
                    verdict.errors.Add(AsciiText::TrimWhitespace(raw));
                } else if (line->priority == 'W') {
                    verdict.warnings.Add(AsciiText::TrimWhitespace(raw));
                }
            }
            return verdict;
        }

        struct Percentiles {
            double p50 = 0.0;
            double p95 = 0.0;
        };

        /// The numbers of the frame report
        struct Measurement {
            int64_t frames = 0;
            Percentiles cpuMs;
            /// Nothing where the device gives no GPU time
            Optional<Percentiles> gpuMs;
            Percentiles frameMs;
            Percentiles drawCalls;
            Percentiles triangles;
        };

        Optional<Percentiles> ReadPercentiles(JsonView object, StringView key) {
            const Optional<JsonView> member = FindParam(object, key);
            if (!member || !member->IsObject()) {
                return std::nullopt;
            }
            const Optional<double> p50 = GetParamNumber(*member, "p50");
            const Optional<double> p95 = GetParamNumber(*member, "p95");
            if (!p50 || !p95) {
                return std::nullopt;
            }
            return Percentiles{*p50, *p95};
        }

        Optional<Measurement> ParseMeasurement(StringView json) {
            JsonTape tape;
            if (!tape.Parse(json)) {
                return std::nullopt;
            }
            const JsonView root(tape, 0);
            if (!root.IsObject()) {
                return std::nullopt;
            }
            const Optional<int64_t> frames = GetParamInt(root, "frames");
            const Optional<Percentiles> cpuMs = ReadPercentiles(root, "cpuMs");
            const Optional<Percentiles> frameMs = ReadPercentiles(root, "frameMs");
            const Optional<Percentiles> drawCalls = ReadPercentiles(root, "drawCalls");
            const Optional<Percentiles> triangles = ReadPercentiles(root, "triangles");
            const Optional<JsonView> gpu = FindParam(root, "gpuMs");
            const Optional<Percentiles> gpuMs = ReadPercentiles(root, "gpuMs");
            if (!frames || !cpuMs || !frameMs || !drawCalls || !triangles || !gpu || (!gpuMs && !gpu->IsNull())) {
                return std::nullopt;
            }
            return Measurement{*frames, *cpuMs, gpuMs, *frameMs, *drawCalls, *triangles};
        }

        void Say(File& log, StringView line) {
            // Nothing can be told about a log that cannot be written
            static_cast<void>(log.Write(line));
            static_cast<void>(log.Write("\n"));
            static_cast<void>(log.Flush());
        }

        void WritePercentiles(JsonWriter& writer, StringView key, const Percentiles& values) {
            writer.Key(key);
            writer.BeginObject();
            writer.Member("p50", values.p50);
            writer.Member("p95", values.p95);
            writer.EndObject();
        }

        void WriteLines(JsonWriter& writer, StringView key, const Vector<String>& lines) {
            writer.Key(key);
            writer.BeginArray();
            for (const String& line : lines) {
                writer.Value(StringView(line));
            }
            writer.EndArray();
        }

        class DeviceRun {
        public:
            DeviceRun(const ExportDeviceRunRequest& request, File& log, const ExportStoredRunner& runTool, const std::atomic<bool>& cancel)
                : _request(request), _log(log), _runTool(runTool), _cancel(cancel) {}

            std::expected<void, String> Make() {
                if (!_request.screenshot.empty()) {
                    // The picture of an earlier run is no picture of this one; most often there is none
                    static_cast<void>(RemoveFile(_request.screenshot));
                }
                if (!IsExportAndroidPackageName(_request.package)) {
                    return std::unexpected(Format("'{}' is no Android package name", _request.package));
                }
                Step(1, "device");
                if (auto picked = PickDevice(); !picked) {
                    return picked;
                }
                AskWhetherEmulator();
                Step(2, "install");
                if (auto installed = Install(); !installed) {
                    return installed;
                }
                Step(3, "start and measure");
                if (auto started = Start(); !started) {
                    return started;
                }
                // The app was started, so the screen is worth a picture however the measuring ends
                std::expected<void, String> measured = Measure();
                if (!_cancel.load()) {
                    Step(4, "picture of the screen");
                    TakeScreenshot();
                }
                return measured;
            }

            String MakeReport(StringView error) const {
                String text;
                JsonWriter writer(text);
                writer.BeginObject();
                if (_device) {
                    writer.Member("serial", StringView(_device->serial));
                    writer.Member("model", StringView(_device->model));
                    writer.Member("emulator", _device->emulator);
                }
                writer.Member("package", StringView(_request.package));
                if (_device && _device->emulator) {
                    writer.Member("note", kEmulatorNote);
                }
                if (_measurement) {
                    WriteMeasurement(writer, *_measurement);
                }
                WriteLines(writer, "errors", _verdict.errors.lines);
                WriteLines(writer, "warnings", _verdict.warnings.lines);
                writer.Member("errorCount", _verdict.errors.count);
                writer.Member("warningCount", _verdict.warnings.count);
                if (_pictured) {
                    writer.Member("screenshot", StringView(_request.screenshot));
                }
                if (!error.empty()) {
                    writer.Member("error", error);
                }
                writer.EndObject();
                return text;
            }

            void SayFindings() {
                for (const ReportedLines* found : {&_verdict.errors, &_verdict.warnings}) {
                    for (const String& line : found->lines) {
                        Say(_log, line);
                    }
                }
                if (_measurement) {
                    Say(_log, Format("frame time p50 {} ms, p95 {} ms over {} frames", _measurement->frameMs.p50, _measurement->frameMs.p95, _measurement->frames));
                }
            }

        private:
            static void WriteMeasurement(JsonWriter& writer, const Measurement& measured) {
                writer.Member("frames", measured.frames);
                if (measured.frameMs.p50 > 0.0) {
                    // To one decimal: more says nothing of a phone
                    writer.Member("fps", std::round(kMillisecondsPerSecond * 10.0 / measured.frameMs.p50) / 10.0);
                }
                WritePercentiles(writer, "cpuMs", measured.cpuMs);
                if (measured.gpuMs) {
                    WritePercentiles(writer, "gpuMs", *measured.gpuMs);
                } else {
                    writer.Key("gpuMs");
                    writer.Null();
                    writer.Member("gpuNote", kGpuNote);
                }
                WritePercentiles(writer, "frameMs", measured.frameMs);
                WritePercentiles(writer, "drawCalls", measured.drawCalls);
                WritePercentiles(writer, "triangles", measured.triangles);
            }

            void Step(uint32_t number, StringView name) {
                Say(_log, Format("== step {}/{}: {}", number, kStepCount, name));
            }

            std::expected<void, String> Checkpoint() const {
                if (_cancel.load()) {
                    return std::unexpected(String("cancelled"));
                }
                return {};
            }

            /// `adb -s <serial> <arguments>`; a cancel kills it
            template <typename... TArguments>
            std::expected<ToolResult, String> Adb(ToolRunLimits limits, TArguments&&... arguments) {
                const StringView argv[] = {_request.adb, "-s", _device->serial, StringView(arguments)...};
                limits.cancel = &_cancel;
                return _runTool(argv, limits);
            }

            /// One step that has to succeed, with its command in the log
            template <typename... TArguments>
            std::expected<String, String> RequireAdb(TArguments&&... arguments) {
                if (auto checked = Checkpoint(); !checked) {
                    return std::unexpected(checked.error());
                }
                String command = Format("$ adb -s {}", _device->serial);
                ((command += Format(" {}", StringView(arguments))), ...);
                Say(_log, command);
                const auto result = Adb({}, arguments...);
                if (!result) {
                    return std::unexpected(result.error());
                }
                String said = result->standardOutput + result->standardError;
                if (result->exitCode != 0) {
                    return std::unexpected(Format("{} failed ({}): {}", command, result->exitCode, AsciiText::TrimWhitespace(said)));
                }
                return said;
            }

            std::expected<void, String> PickDevice() {
                if (auto checked = Checkpoint(); !checked) {
                    return checked;
                }
                const auto listed = ListExportAdbDevices(_runTool, _request.adb, &_cancel);
                if (!listed) {
                    return std::unexpected(listed.error());
                }
                if (!_request.serial.empty()) {
                    const auto found = eastl::find_if(listed->begin(), listed->end(), [this](const ExportAdbDevice& device) { return device.serial == _request.serial; });
                    if (found == listed->end()) {
                        const String names = StringUtils::Join(*listed, ", ", [](const ExportAdbDevice& device) -> const auto& { return device.serial; });
                        return std::unexpected(Format("no device '{}' is connected: adb names {}", _request.serial, names));
                    }
                    if (found->state != ExportAdbState::Device) {
                        return std::unexpected(Format("device {} is {}: {}", found->serial, ExportAdbStateWord(found->state), ExportAdbStateAdvice(found->state)));
                    }
                    _device = *found;
                    return {};
                }
                String ready;
                String waiting;
                size_t readyCount = 0;
                for (const ExportAdbDevice& device : *listed) {
                    if (device.state == ExportAdbState::Device) {
                        ++readyCount;
                        ready += Format("{}{}", ready.empty() ? "" : ", ", device.serial);
                        _device = device;
                    } else {
                        waiting += Format("{}{} is {}: {}", waiting.empty() ? "" : "; ", device.serial, ExportAdbStateWord(device.state), ExportAdbStateAdvice(device.state));
                    }
                }
                if (readyCount == 1) {
                    return {};
                }
                _device.reset();
                if (readyCount == 0) {
                    return std::unexpected(Format("no device is ready: {}", waiting));
                }
                return std::unexpected(Format("several devices are ready ({}): name one by its serial", ready));
            }

            void AskWhetherEmulator() {
                for (const StringView property : kEmulatorProperties) {
                    if (_device->emulator) {
                        return;
                    }
                    const auto value = Adb({}, "shell", "getprop", property);
                    _device->emulator = value && AsciiText::TrimWhitespace(value->standardOutput) == "1";
                }
            }

            std::expected<void, String> Install() {
                if (auto checked = Checkpoint(); !checked) {
                    return checked;
                }
                Say(_log, Format("$ adb -s {} install -r -d {}", _device->serial, _request.apk));
                // Never `uninstall`: the person's saves live in the app
                const auto result = Adb(ToolRunLimits{.timeoutMs = kInstallTimeoutMs}, "install", "-r", "-d", _request.apk);
                if (!result) {
                    return std::unexpected(result.error());
                }
                const String said = result->standardOutput + result->standardError;
                Say(_log, AsciiText::TrimWhitespace(said));
                if (result->exitCode == 0 && said.find("Failure [") == String::npos) {
                    return {};
                }
                StringView reason;
                for (const StringView raw : StringUtils::Split(said, '\n')) {
                    const StringView line = AsciiText::TrimWhitespace(raw);
                    if (line.find("INSTALL_") != StringView::npos) {
                        reason = line;
                        break;
                    }
                    if (!line.empty()) {
                        reason = line;
                    }
                }
                StringView advice = "see the lines above";
                for (const InstallAdvice& known : kInstallAdvice) {
                    if (reason.find(known.code) != StringView::npos) {
                        advice = known.advice;
                    }
                }
                return std::unexpected(Format("the APK was not installed: {} ({})", reason, advice));
            }

            std::expected<void, String> Start() {
                // A screen that is off draws no frame. Some phones refuse a key press over USB, and the run may still work
                const auto woken = Adb({}, "shell", "input", "keyevent", "KEYCODE_WAKEUP");
                if (!woken || woken->exitCode != 0) {
                    Say(_log, "the screen could not be woken: unlock the device");
                }
                if (auto stopped = RequireAdb("shell", "am", "force-stop", _request.package); !stopped) {
                    return std::unexpected(stopped.error());
                }
                // Cleared, or a report of an earlier run would be read as this one's
                if (auto cleared = RequireAdb("logcat", "-c"); !cleared) {
                    return std::unexpected(cleared.error());
                }
                const String component = Format("{}/{}", _request.package, kActivity);
                const String frames = Format("{}", _request.frames);
                const auto started = RequireAdb("shell", "am", "start", "-n", component, "--ei", kExportDeviceFramesExtra, frames);
                if (!started) {
                    return std::unexpected(started.error());
                }
                // `am` exits 0 when it has no such activity
                if (const size_t at = started->find("Error:"); at != String::npos) {
                    return std::unexpected(Format("the app was not started: {}", AsciiText::TrimWhitespace(StringView(*started).substr(at))));
                }
                return {};
            }

            std::expected<void, String> Pause() const {
                const uint64_t end = SDL_GetTicks() + _request.pollMs;
                while (true) {
                    if (auto checked = Checkpoint(); !checked) {
                        return checked;
                    }
                    const uint64_t now = SDL_GetTicks();
                    if (now >= end) {
                        return {};
                    }
                    SDL_Delay(static_cast<uint32_t>(std::min<uint64_t>(end - now, kCancelSliceMs)));
                }
            }

            std::expected<void, String> Measure() {
                const uint64_t deadline = SDL_GetTicks() + _request.timeoutMs;
                bool seen = false;
                while (true) {
                    if (auto paused = Pause(); !paused) {
                        return paused;
                    }
                    // Asked before the log is read, so all a process that has ended wrote is in the log
                    const auto process = Adb({}, "shell", "pidof", _request.package);
                    if (!process) {
                        return std::unexpected(process.error());
                    }
                    const StringView pids = process->exitCode == 0 ? AsciiText::TrimWhitespace(process->standardOutput) : StringView{};
                    const bool alive = !pids.empty();
                    for (const StringView pid : StringUtils::Split(pids, ' ')) {
                        AddPid(_appPids, pid);
                    }
                    const auto log =
                        Adb(ToolRunLimits{.maxOutputBytes = kMaxLogcatBytes}, "logcat", "-d", "-v", "brief", "-s", "Bagi:V", "SDL:V", "SDL/APP:V", "AndroidRuntime:E", "linker:E", "DEBUG:V");
                    if (!log) {
                        return std::unexpected(log.error());
                    }
                    if (log->exitCode != 0) {
                        return std::unexpected(Format("the device stopped answering: {}", AsciiText::TrimWhitespace(log->standardError)));
                    }
                    _verdict = JudgeLog(log->standardOutput, _request.package, _appPids);
                    if (_verdict.failure) {
                        return std::unexpected(*_verdict.failure);
                    }
                    if (_verdict.report) {
                        _measurement = ParseMeasurement(*_verdict.report);
                        if (!_measurement) {
                            return std::unexpected(Format("the frame report of the app cannot be read: {}", _verdict.report->substr(0, kMaxReportedLineBytes)));
                        }
                        return {};
                    }
                    if (alive) {
                        seen = true;
                    } else if (seen || _verdict.started) {
                        return std::unexpected(String("the app started and then ended without a frame report"));
                    }
                    if (SDL_GetTicks() >= deadline) {
                        const uint32_t seconds = _request.timeoutMs / static_cast<uint32_t>(kMillisecondsPerSecond);
                        if (!_verdict.started) {
                            return std::unexpected(Format("no start line in {} s: the app did not start", seconds));
                        }
                        return std::unexpected(Format("no frame report in {} s: the screen may be locked, or the APK was made by an older engine, which logs none", seconds));
                    }
                }
            }

            void TakeScreenshot() {
                if (_request.screenshot.empty()) {
                    return;
                }
                const auto taken = Adb(ToolRunLimits{.maxOutputBytes = kMaxPictureBytes}, "exec-out", "screencap", "-p");
                // A device with two screens writes a warning before the picture
                const size_t start = taken && taken->exitCode == 0 ? taken->standardOutput.find(kPngSignature.data(), 0, kPngSignature.size()) : String::npos;
                if (start == String::npos) {
                    Say(_log, Format("no picture of the screen: {}", taken ? StringView(taken->standardError) : StringView(taken.error())));
                    return;
                }
                auto file = File::Open(_request.screenshot, FileMode::Write);
                if (!file) {
                    Say(_log, file.error());
                    return;
                }
                const auto written = file->Write(StringView(taken->standardOutput).substr(start));
                const auto closed = file->Close();
                if (!written || !closed) {
                    Say(_log, written ? closed.error() : written.error());
                    return;
                }
                _pictured = true;
            }

            const ExportDeviceRunRequest& _request;
            File& _log;
            const ExportStoredRunner& _runTool;
            const std::atomic<bool>& _cancel;
            Optional<ExportAdbDevice> _device;
            LogVerdict _verdict;
            /// Of every look so far: `pidof` no longer names a process that has ended
            Vector<String> _appPids;
            Optional<Measurement> _measurement;
            bool _pictured = false;
        };

    }  // namespace

    int RunExportDevice(const ExportDeviceRunRequest& request, File& log, const ExportStoredRunner& runTool, const std::atomic<bool>& cancel, String& report) {
        DeviceRun run(request, log, runTool, cancel);
        const std::expected<void, String> made = run.Make();
        run.SayFindings();
        if (cancel.load()) {
            Say(log, "== export cancelled");
            report = run.MakeReport({});
            return kExportExitCancelled;
        }
        report = run.MakeReport(made ? StringView() : StringView(made.error()));
        if (!made) {
            // The export's mark of a failure, which the window's list knows
            Say(log, Format("== export failed: {}", made.error()));
            return 1;
        }
        Say(log, "== run ok");
        return 0;
    }

    int RunExportDeviceList(StringView adb, File& log, const ExportStoredRunner& runTool, const std::atomic<bool>& cancel, String& report) {
        Say(log, "== devices");
        const auto listed = ListExportAdbDevices(runTool, adb, &cancel);
        JsonWriter writer(report);
        writer.BeginObject();
        writer.Key("devices");
        writer.BeginArray();
        if (listed) {
            for (const ExportAdbDevice& device : *listed) {
                Say(log, Format("{} {} {}", device.serial, ExportAdbStateWord(device.state), device.model));
                writer.BeginObject();
                writer.Member("serial", StringView(device.serial));
                writer.Member("model", StringView(device.model));
                writer.Member("state", ExportAdbStateWord(device.state));
                writer.Member("emulator", device.emulator);
                writer.EndObject();
            }
        }
        writer.EndArray();
        if (!listed) {
            writer.Member("error", StringView(listed.error()));
        }
        writer.EndObject();
        if (cancel.load()) {
            return kExportExitCancelled;
        }
        if (!listed) {
            Say(log, Format("== export failed: {}", listed.error()));
            return 1;
        }
        return 0;
    }

    std::expected<Vector<ExportAdbDevice>, String> ParseExportDeviceList(StringView report) {
        const auto refuse = [] { return std::unexpected(String("the list of devices cannot be read")); };
        JsonTape tape;
        if (!tape.Parse(report)) {
            return refuse();
        }
        const JsonView root(tape, 0);
        if (!root.IsObject()) {
            return refuse();
        }
        if (const Optional<String> error = GetParamString(root, "error")) {
            return std::unexpected(*error);
        }
        const Optional<JsonView> listed = FindParam(root, "devices");
        if (!listed || !listed->IsArray()) {
            return refuse();
        }
        Vector<ExportAdbDevice> devices;
        for (const JsonView item : listed->Items()) {
            const Optional<String> serial = item.IsObject() ? GetParamString(item, "serial") : std::nullopt;
            const Optional<String> model = item.IsObject() ? GetParamString(item, "model") : std::nullopt;
            const Optional<String> state = item.IsObject() ? GetParamString(item, "state") : std::nullopt;
            const Optional<bool> emulator = item.IsObject() ? GetParamBool(item, "emulator") : std::nullopt;
            if (!serial || !model || !state || !emulator) {
                return refuse();
            }
            devices.push_back(ExportAdbDevice{*serial, *model, ExportAdbStateOfWord(*state), *emulator});
        }
        return devices;
    }

}  // namespace BECore
