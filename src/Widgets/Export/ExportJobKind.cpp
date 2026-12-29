#include "ExportJobKind.h"

#include <BECore/Control/JsonWriter.h>
#include <Widgets/Export/ExportPanelModel.h>

namespace BECore {

    namespace {

        StringView StateWord(ExportTargetState state) {
            switch (state) {
                case ExportTargetState::Waiting:
                    return "waiting";
                case ExportTargetState::Running:
                    return "running";
                case ExportTargetState::Succeeded:
                    return "succeeded";
                case ExportTargetState::Failed:
                    return "failed";
                case ExportTargetState::Cancelled:
                    return "cancelled";
            }
            return {};
        }

        StringView KindWord(ExportLineKind kind) {
            switch (kind) {
                case ExportLineKind::Plain:
                    break;
                case ExportLineKind::Step:
                    return "step";
                case ExportLineKind::Warning:
                    return "warning";
                case ExportLineKind::Error:
                    return "error";
            }
            return {};
        }

        StringView UploadWord(ExportUploadStatus status) {
            switch (status) {
                case ExportUploadStatus::Sent:
                    return "sent";
                case ExportUploadStatus::Already:
                    return "already";
                case ExportUploadStatus::Failed:
                    return "failed";
            }
            return {};
        }

        /// The result of an ended run; the folder is that of the first target that succeeded
        void WriteResult(String& out, uint32_t errors, uint32_t warnings, const String& folder, StringView page, const Vector<ExportTargetRun>& targets, StringView device) {
            JsonWriter writer(out);
            writer.BeginObject();
            if (!device.empty()) {
                writer.Key("device");
                writer.Raw(device);
            }
            writer.Member("errors", errors);
            if (!folder.empty()) {
                writer.Member("folder", folder);
            }
            if (!page.empty()) {
                writer.Member("page", page);
            }
            writer.Key("targets");
            writer.BeginArray();
            for (const ExportTargetRun& target : targets) {
                writer.BeginObject();
                writer.Member("platform", EnumUtils<ExportPlatform>::ToString(target.platform));
                writer.Member("state", StateWord(target.state));
                if (!target.folder.empty()) {
                    writer.Member("folder", target.folder);
                }
                if (!target.error.empty()) {
                    writer.Member("error", target.error);
                }
                if (target.upload) {
                    writer.Member("upload", UploadWord(*target.upload));
                }
                if (!target.uploadError.empty()) {
                    writer.Member("uploadError", target.uploadError);
                }
                writer.EndObject();
            }
            writer.EndArray();
            writer.Member("warnings", warnings);
            writer.EndObject();
        }

    }  // namespace

    bool ExportJobKind::IsRunning() const {
        _model.PollExport();
        return _model._process != nullptr;
    }

    void ExportJobKind::Read(ControlJobReading& reading) {
        _model.PollExport();
        _model.SyncView();
        reading.text = _model._view.status;
        switch (_model._state) {
            case ExportState::Succeeded:
                reading.state = ControlJobState::Succeeded;
                break;
            case ExportState::Failed:
                reading.state = ControlJobState::Failed;
                reading.error = _model._reason;
                break;
            case ExportState::Cancelled:
                reading.state = ControlJobState::Cancelled;
                break;
            case ExportState::Idle:
            case ExportState::Running:
                reading.state = ControlJobState::Running;
                if (_model._upload.Send().IsRunning()) {
                    reading.fraction = _model._upload.Send().GetFraction();
                }
                return;
        }
        WriteResult(reading.result, _model._log.GetErrorCount(), _model._log.GetWarningCount(), _model._view.resultFolder, _model._view.pageUrl, _model._targets,
                    _model._deviceRun ? StringView(_model._device.GetReport()) : StringView());
    }

    ControlJobLineWindow ExportJobKind::ReadLines(uint64_t from, size_t max, Vector<ControlJobLine>& out) {
        _model.PollExport();
        const ExportLog& log = _model._log;
        const uint64_t oldest = log.GetDroppedCount();
        const uint64_t next = oldest + log.GetLineCount();
        for (uint64_t n = std::max(from, oldest); n < next && out.size() < max; ++n) {
            const ExportLine& line = log.GetLine(static_cast<size_t>(n - oldest));
            out.push_back({line.text, String(KindWord(line.kind))});
        }
        return {oldest, next};
    }

    void ExportJobKind::Cancel() {
        _model.Cancel();
    }

}  // namespace BECore
