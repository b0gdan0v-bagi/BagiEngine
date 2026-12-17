#pragma once

#include <BECore/Types/Types.h>

namespace BECore {

    class ControlService;

    /// The error code of a job id that no job has (never made, or dropped after kMaxFinishedJobs newer ones ended)
    inline constexpr StringView kUnknownJobCode = "unknown_job";

    /**
     * @brief Registers the methods that follow the long operations of `service.Jobs()` (`.claude/rules/control-jobs-api.md` is the contract).
     *
     * - `job_status {id, wait?, since?}`: the state of a job, its progress, the lines from `since` on and, once it ended, its result. `wait` (seconds, 0 to kMaxJobWaitSeconds,
     *   clamped) parks the call until the job ends or the time is up: it holds back no other request. A `wait` inside a `batch` is `invalid_params`.
     * - `job_cancel {id}`: asks the job's kind to cancel and answers the state; a job that ended answers its state.
     * - `job_list`: the running jobs, then the finished, newest first.
     *
     * A job is made by `editor_command` of a long row, never by these methods. Registering twice replaces the handlers.
     */
    void RegisterJobsControl(ControlService& service);

}  // namespace BECore
