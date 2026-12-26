#include "ExportDevice.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <Generated/ExportDevice.gen.hpp>
#include <Widgets/Export/Device/ExportDeviceRun.h>
#include <Widgets/Export/ExportAndroidProject.h>
#include <Widgets/Export/ExportProject.h>

namespace BECore {

    namespace {

        constexpr StringView kApkSuffix = ".apk";

        String TextOf(JsonView object, StringView key) {
            Optional<String> text = GetParamString(object, key);
            return text ? std::move(*text) : String();
        }

        /// "p50 4 ms, p95 6 ms", or nothing when @p key holds no such pair
        String PercentilesOf(JsonView report, StringView key) {
            const Optional<JsonView> values = FindParam(report, key);
            if (!values || !values->IsObject()) {
                return {};
            }
            const Optional<double> p50 = GetParamNumber(*values, "p50");
            const Optional<double> p95 = GetParamNumber(*values, "p95");
            return p50 && p95 ? Format("p50 {} ms, p95 {} ms", *p50, *p95) : String();
        }

        String SummaryOf(JsonView report) {
            String summary;
            const String model = TextOf(report, "model");
            if (const String serial = TextOf(report, "serial"); !serial.empty()) {
                summary = Format("Last run on {} ({})\n", model.empty() ? serial : model, serial);
            }
            if (const String frame = PercentilesOf(report, "frameMs"); !frame.empty()) {
                const Optional<double> fps = GetParamNumber(report, "fps");
                summary += Format("Frame time: {}{}\n", frame, fps ? Format(", {} fps", *fps) : String());
                const String gpu = PercentilesOf(report, "gpuMs");
                summary += Format("GPU time: {}\n", gpu.empty() ? String("not measured") : gpu);
            }
            if (const String note = TextOf(report, "note"); !note.empty()) {
                summary += Format("Note: {}\n", note);
            }
            if (const String error = TextOf(report, "error"); !error.empty()) {
                summary += Format("Failed: {}\n", error);
            }
            const Optional<int64_t> errors = GetParamInt(report, "errorCount");
            const Optional<int64_t> warnings = GetParamInt(report, "warningCount");
            summary += Format("Errors in the log: {}, warnings: {}", errors.value_or(0), warnings.value_or(0));
            return summary;
        }

    }  // namespace

    std::expected<ExportDeviceApp, String> ReadExportDeviceApp(const Path& folder) {
        const auto manifest = ReadProjectManifest(folder);
        if (!manifest) {
            return std::unexpected(manifest.error());
        }
        auto name = ExportProgramName(StringView(manifest->_name.data(), manifest->_name.size()));
        if (!name) {
            return std::unexpected(name.error());
        }
        // Only what the settings read: a project the package refuses for its app may still be exported by the script
        ExportProject project;
        project.folder = folder;
        project.name = std::move(*name);
        project.title = manifest->_name;
        auto settings = ReadExportAndroidSettings(project);
        if (!settings) {
            return std::unexpected(settings.error());
        }
        return ExportDeviceApp{std::move(settings->package), Format("{}{}", project.name, kApkSuffix)};
    }

    void ExportDevice::StartList(IExportLauncher& launcher, StringView adb, StringView log) {
        if (_list) {
            return;
        }
        auto started = launcher.StartDeviceList(adb, log);
        if (!started) {
            _devices.clear();
            _listProblem = std::move(started.error());
            _listed = true;
            return;
        }
        _list = std::move(*started);
    }

    bool ExportDevice::PollList() {
        if (!_list || !_list->Poll()) {
            return false;
        }
        auto devices = ParseExportDeviceList(_list->GetReport());
        _list.reset();
        _listed = true;
        _devices.clear();
        _listProblem.clear();
        if (devices) {
            _devices = std::move(*devices);
        } else {
            _listProblem = std::move(devices.error());
        }
        return true;
    }

    void ExportDevice::BeginRun(StringView screenshot) {
        _report.clear();
        _summary.clear();
        _error.clear();
        _model.clear();
        _note.clear();
        _screenshot.assign(screenshot.data(), screenshot.size());
    }

    void ExportDevice::EndRun(StringView report) {
        const String picture = std::move(_screenshot);
        _screenshot.clear();
        JsonTape tape;
        if (!tape.Parse(report) || !JsonView(tape, 0).IsObject()) {
            return;
        }
        const JsonView root(tape, 0);
        _report.assign(report.data(), report.size());
        _summary = SummaryOf(root);
        _error = TextOf(root, "error");
        _model = TextOf(root, "model");
        _note = TextOf(root, "note");
        // The run names the picture only when it wrote one
        if (!TextOf(root, "screenshot").empty()) {
            _screenshot = picture;
        }
    }

}  // namespace BECore
