#include "ExportJobKind.h"

#include <BECore/Control/JsonWriter.h>
#include <Widgets/Export/ExportPanelModel.h>

namespace BECore {

    namespace {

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
            case ExportState::Succeeded: {
                reading.state = ControlJobState::Succeeded;
                JsonWriter writer(reading.result);
                writer.BeginObject();
                writer.Member("errors", _model._log.GetErrorCount());
                writer.Member("folder", _model._view.resultFolder);
                writer.Member("warnings", _model._log.GetWarningCount());
                writer.EndObject();
                break;
            }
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
                break;
        }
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
