#pragma once

#include <BECore/Control/ControlJobs.h>

namespace BECore {

    class ScenarioRunner;

    /// The name of the kind: the prefix of the job ids and the `jobKind` of a long editor command that starts a run
    inline constexpr StringView kScenarioJobKind = "scenario";

    /**
     * @brief The job kind `scenario`: the runner's own run, read through `job_status`.
     *
     * A view over the runner: it keeps nothing but the operation serial. A line is one ended scenario, the result is the report.
     */
    class ScenarioJobKind final : public IControlJobKind {
    public:
        explicit ScenarioJobKind(ScenarioRunner& runner) : _runner(runner) {}

        /// Called by who started a run, whoever that was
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
        /// The scenarios of the report that have ended
        [[nodiscard]] size_t CountEnded() const;

        ScenarioRunner& _runner;
        uint64_t _operation = 0;
    };

}  // namespace BECore
