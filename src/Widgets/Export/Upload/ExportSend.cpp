#include "ExportSend.h"

#include <EASTL/algorithm.h>
#include <Widgets/Export/ExportLog.h>

namespace BECore {

    namespace {

        uint64_t EndOfLines(const ExportLog& log) {
            return log.GetDroppedCount() + log.GetLineCount();
        }

    }  // namespace

    ExportSendOutcome ReadExportSendOutcome(StringView report, size_t count, int exitCode, StringView lastLine) {
        ExportSendOutcome outcome;
        const auto parsed = ParseExportUploadReport(report);
        if (!parsed) {
            if (!report.empty()) {
                outcome.error = parsed.error();
            } else if (!lastLine.empty() && !ParseExportUploadProgress(lastLine)) {
                outcome.error.assign(lastLine.data(), lastLine.size());
            } else {
                outcome.error = Format("the upload ended with exit code {}", exitCode);
            }
            outcome.builds.resize(count, {ExportUploadStatus::Failed, outcome.error});
            return outcome;
        }
        const String unnamed = parsed->error.empty() ? String("the upload tool did not say why") : parsed->error;
        for (size_t i = 0; i < count; ++i) {
            ExportUploadBuild build = i < parsed->builds.size() ? parsed->builds[i] : ExportUploadBuild{};
            if (build.status == ExportUploadStatus::Failed) {
                if (build.error.empty()) {
                    build.error = unnamed;
                }
                if (outcome.error.empty()) {
                    outcome.error = build.error;
                }
            }
            outcome.builds.push_back(std::move(build));
        }
        if (!parsed->ok && outcome.error.empty()) {
            outcome.error = unnamed;
        }
        outcome.page = parsed->page;
        return outcome;
    }

    void ExportSend::Begin(Vector<size_t> targets, const ExportLog& log) {
        _targets = std::move(targets);
        _firstLine = EndOfLines(log);
        _nextLine = _firstLine;
        _fraction = 0.0f;
    }

    bool ExportSend::Holds(size_t index) const {
        return eastl::find(_targets.begin(), _targets.end(), index) != _targets.end();
    }

    void ExportSend::ReadProgress(const ExportLog& log) {
        const uint64_t oldest = log.GetDroppedCount();
        for (uint64_t line = std::max(_nextLine, oldest); line < EndOfLines(log); ++line) {
            if (const Optional<float> fraction = ParseExportUploadProgress(log.GetLine(static_cast<size_t>(line - oldest)).text)) {
                _fraction = *fraction;
            }
        }
        _nextLine = EndOfLines(log);
    }

    ExportSendOutcome ExportSend::ReadOutcome(int exitCode, StringView report, const ExportLog& log) const {
        StringView lastLine;
        if (EndOfLines(log) > _firstLine) {
            lastLine = log.GetLine(log.GetLineCount() - 1).text;
        }
        return ReadExportSendOutcome(report, _targets.size(), exitCode, lastLine);
    }

}  // namespace BECore
