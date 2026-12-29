// The run of the Export window's APK on a device (Device/CLAUDE.md)

#include <Widgets/Console/EditorLauncher.h>
#include <Widgets/Export/Device/ExportAdb.h>
#include <Widgets/Export/Device/ExportDeviceRun.h>
#include <Widgets/Export/ExportPanelModel.h>

namespace BECore {

    namespace {

        constexpr StringView kDeviceLogName = "export-device.log";
        constexpr StringView kDeviceScreenshotName = "export-device.png";

    }  // namespace

    std::expected<const ExportTargetRun*, String> ExportPanelModel::FindApk() const {
        for (const ExportTargetRun& target : _targets) {
            if (target.platform != ExportPlatform::Android || target.state != ExportTargetState::Succeeded || target.folder.empty()) {
                continue;
            }
            if (!target.app) {
                return std::unexpected(Format("The APK cannot be run: {}", target.appProblem));
            }
            return &target;
        }
        return std::unexpected(String("No APK yet: tick Android and export first"));
    }

    void ExportPanelModel::RunOnDevice(StringView serial) {
        if (_process) {
            return;
        }
        const Optional<String>& adb = GetExportAdb();
        if (!adb) {
            ShowProblem(String(kExportNoAdbReason));
            return;
        }
        const auto apk = FindApk();
        if (!apk) {
            ShowProblem(apk.error());
            return;
        }
        const ExportTargetRun& target = **apk;
        const auto logPath = BesideLog(kDeviceLogName);
        const auto screenshot = BesideLog(kDeviceScreenshotName);
        if (!logPath || !screenshot) {
            ShowProblem(Format("Not run: {}", logPath ? screenshot.error() : logPath.error()));
            return;
        }
        ExportDeviceRunRequest request;
        request.adb = *adb;
        request.serial.assign(serial.data(), serial.size());
        request.apk = String((Path(target.folder) / target.app->apk).View());
        request.package = target.app->package;
        request.screenshot = *screenshot;

        _cancelRequested = false;
        _runNoted = false;
        _upload.LeaveAlone();
        _deviceRun = true;
        _device.BeginRun(request.screenshot);
        // The job of a run on a device has its lines only; the export's stay in its file
        _log.Follow({});
        SetState(ExportState::Running);
        const auto followed = FollowNewLog(*logPath);
        const auto launched = followed ? Adopt(Launcher().StartDeviceRun(request, *followed)) : std::expected<void, String>(std::unexpected(followed.error()));
        if (!launched) {
            _reason = Format("Run on device failed: {}", launched.error());
            LOG_WARNING("Export: {}", _reason);
            SetState(ExportState::Failed);
        }
    }

    void ExportPanelModel::FinishDeviceRun(int exitCode) {
        _device.EndRun(_process->GetReport());
        _process.reset();
        _reason.clear();
        if (exitCode == 0) {
            SetState(ExportState::Succeeded);
        } else if (exitCode == kExportExitCancelled) {
            SetState(ExportState::Cancelled);
        } else {
            const String why = !_device.GetError().empty() ? _device.GetError() : !_log.GetFailure().empty() ? String(_log.GetFailure()) : Format("it ended with exit code {}", exitCode);
            _reason = Format("Run on device failed: {}", why);
            SetState(ExportState::Failed);
        }
    }

    void ExportPanelModel::OpenScreenshot() {
        if (_device.GetScreenshot().empty()) {
            ShowProblem("There is no picture of a run on a device");
            return;
        }
        if (const auto opened = _folderOpener(FileUrlOf(_device.GetScreenshot())); !opened) {
            ShowProblem(Format("Could not open the picture: {}", opened.error()));
        } else {
            _viewStale = true;
        }
    }

    void ExportPanelModel::SyncDeviceView() {
        if (!_view.offersAndroid) {
            return;
        }
        const bool hasAdb = GetExportAdb().has_value();
        const auto apk = FindApk();
        const bool idle = _state != ExportState::Running;
        const Vector<ExportAdbDevice>& devices = _device.GetDevices();
        _view.devices.resize(devices.size());
        bool ready = false;
        for (size_t i = 0; i < devices.size(); ++i) {
            const ExportAdbDevice& device = devices[i];
            ExportDeviceRow& row = _view.devices[i];
            row.serial = device.serial;
            row.model = device.model;
            const bool usable = device.state == ExportAdbState::Device;
            ready = ready || usable;
            const StringView advice = ExportAdbStateAdvice(device.state);
            row.state = advice.empty() ? String(ExportAdbStateWord(device.state)) : Format("{}: {}", ExportAdbStateWord(device.state), advice);
            row.canRun = usable && idle && apk.has_value() && hasAdb;
        }
        _view.hasDevices = !devices.empty();
        _view.canRefreshDevices = hasAdb && !_device.IsListing();
        String note;
        if (!hasAdb) {
            note = kExportNoAdbReason;
        } else if (_device.IsListing()) {
            note = "Looking for devices...";
        } else if (!_device.GetListProblem().empty()) {
            note = _device.GetListProblem();
        } else if (!apk) {
            note = apk.error();
        } else if (!_device.IsListed()) {
            note = "Press Refresh to look for devices";
        } else if (!ready) {
            note = "No device is ready: the State column says what to do";
        }
        _view.deviceNote = std::move(note);
        _view.hasDeviceNote = !_view.deviceNote.empty();
        _view.deviceSummary = _device.GetSummary();
        _view.hasDeviceSummary = !_view.deviceSummary.empty();
        // A run that is going has removed the picture of the one before
        _view.hasDeviceScreenshot = idle && !_device.GetScreenshot().empty();
    }

}  // namespace BECore
