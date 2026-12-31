#pragma once

#include <BECore/Types/Types.h>
#include <Widgets/Export/Upload/ExportUpload.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    class ExportLog;

    /// What a `put` ended with
    struct ExportSendOutcome {
        /// One for each folder sent, in their order
        Vector<ExportUploadBuild> builds;
        /// Why something is not on the artifacts page; empty when all of it is
        String error;
        /// The page that lists the artifacts; empty without one
        String page;
    };

    /// The outcome of a `put` of @p count folders that ended with @p exitCode: by its report line @p report, else @p lastLine, the last it wrote,
    /// is the reason. A folder the report does not name was not sent
    [[nodiscard]] ExportSendOutcome ReadExportSendOutcome(StringView report, size_t count, int exitCode, StringView lastLine);

    /// The send that runs, from its start to its end: which targets of the run go, and how far it is
    class ExportSend {
    public:
        /// A send of @p targets (indices into the run's), whose lines are those of @p log from here on
        void Begin(Vector<size_t> targets, const ExportLog& log);

        /// Forgets the send, so none runs
        void Clear() {
            _targets.clear();
        }

        [[nodiscard]] bool IsRunning() const {
            return !_targets.empty();
        }

        /// Whether the target @p index is one that goes
        [[nodiscard]] bool Holds(size_t index) const;

        /// Takes the progress of the lines of @p log that are new; allocates nothing
        void ReadProgress(const ExportLog& log);

        /// 0 to 1
        [[nodiscard]] float GetFraction() const {
            return _fraction;
        }

        [[nodiscard]] const Vector<size_t>& GetTargets() const {
            return _targets;
        }

        /// The outcome of the send, whose process ended with @p exitCode and the report @p report
        [[nodiscard]] ExportSendOutcome ReadOutcome(int exitCode, StringView report, const ExportLog& log) const;

    private:
        Vector<size_t> _targets;
        /// By the number of the line among all the log had, dropped ones too
        uint64_t _firstLine = 0;
        uint64_t _nextLine = 0;
        float _fraction = 0.0f;
    };

}  // namespace BECore
