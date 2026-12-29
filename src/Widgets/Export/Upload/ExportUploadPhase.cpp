#include "ExportUploadPhase.h"

namespace BECore {

    bool ExportUploadPhase::IsStale(const Path& project) const {
        return ReadExportInputStamp(project) != _stamp;
    }

    ExportSendOutcome ExportUploadPhase::ReadOutcome(int exitCode, StringView report, const ExportLog& log) {
        ExportSendOutcome outcome = _send.ReadOutcome(exitCode, report, log);
        for (const ExportUploadBuild& build : outcome.builds) {
            _sentNew = _sentNew || build.status == ExportUploadStatus::Sent;
        }
        _error = outcome.error;
        return outcome;
    }

}  // namespace BECore
