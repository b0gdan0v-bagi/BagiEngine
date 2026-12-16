#pragma once

#include <BECore/Control/ControlJobs.h>

namespace BECore {

    class ExportPanelModel;

    /// The name of the kind: the `jobKind` of the long row `export.start` and the prefix of the job ids
    inline constexpr StringView kExportJobKind = "export";

    /**
     * @brief The job kind `export`: the Export window's own run, read by an agent through `job_status` (`.claude/rules/control-jobs-api.md`).
     *
     * A view over the model: it keeps no state of its own but the operation serial, and every read first takes the end and the new output of the process, so a job is
     * true while the window is closed. A separate class and not a base of the model, which is a reflected `BE_CLASS`.
     */
    class ExportJobKind final : public IControlJobKind {
    public:
        explicit ExportJobKind(ExportPanelModel& model) : _model(model) {}

        /// Called by the model when it launches a process
        void NoteStarted() {
            ++_operation;
        }

        [[nodiscard]] uint64_t GetOperation() const override {
            return _operation;
        }

        [[nodiscard]] bool IsRunning() const override;
        void Read(ControlJobReading& reading) override;
        ControlJobLineWindow ReadLines(uint64_t from, size_t max, Vector<ControlJobLine>& out) override;
        void Cancel() override;

    private:
        ExportPanelModel& _model;
        uint64_t _operation = 0;
    };

}  // namespace BECore
