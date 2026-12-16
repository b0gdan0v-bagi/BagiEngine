#include "ControlJobsControl.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlJobs.h>
#include <BECore/Control/ControlJobsAnswers.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <chrono>

namespace BECore {

    namespace {

        /// The words of `ControlJobState` as the protocol spells them (lower case, which the enum's own names are not)
        struct StateWords {
            static constexpr auto running = "running"_intern;
            static constexpr auto succeeded = "succeeded"_intern;
            static constexpr auto failed = "failed"_intern;
            static constexpr auto cancelled = "cancelled"_intern;
        };

        PoolString StateWord(ControlJobState state) {
            switch (state) {
                case ControlJobState::Running:
                    return StateWords::running;
                case ControlJobState::Succeeded:
                    return StateWords::succeeded;
                case ControlJobState::Failed:
                    return StateWords::failed;
                case ControlJobState::Cancelled:
                    break;
            }
            return StateWords::cancelled;
        }

        ArenaString StarterName(const ControlJob& job) {
            const String name = job.GetClient() != nullptr ? job.GetClient()->GetAuthorName() : String("engine");
            return ArenaString(name.data(), name.size());
        }

        Optional<double> FractionOf(const ControlJobReading& reading) {
            if (reading.fraction.has_value()) {
                return static_cast<double>(*reading.fraction);
            }
            return std::nullopt;
        }

        /// Writes what a job shows now. @p job and its texts must live until the answer is written
        void FillStatus(ControlJobStatusAnswer& answer, const ControlJob& job, uint64_t since, double waited) {
            const ControlJobReading& reading = job.GetReading();
            answer.client = StarterName(job);
            answer.elapsedSeconds = job.GetElapsedSeconds();
            if (!reading.error.empty()) {
                answer.error = TextView(StringView(reading.error));
            }
            answer.fraction = FractionOf(reading);
            answer.id = TextView(StringView(job.GetId()));
            answer.kind = TextView(StringView(job.GetKind()));
            answer.logNext = job.GetNextLine();
            if (!reading.result.empty()) {
                answer.result = JsonPayload::Text(reading.result);
            }
            answer.state = StateWord(reading.state);
            answer.text = TextView(StringView(reading.text));
            answer.waited = waited;

            const uint64_t first = job.GetFirstLine();
            if (since < first) {
                answer.truncated = true;  // the lines before `first` are gone: the client reads what is kept
            }
            const Vector<ControlJobLine>& lines = job.GetLines();
            for (size_t i = static_cast<size_t>(std::max(since, first) - first); i < lines.size(); ++i) {
                ControlJobLineAnswer& line = answer.lines.emplace_back();
                if (!lines[i].kind.empty()) {
                    line.kind = TextView(StringView(lines[i].kind));
                }
                line.n = first + i;
                line.text = TextView(StringView(lines[i].text));
            }
        }

        void ReplyStatus(ControlCall& call, const ControlJob& job, uint64_t since, double waited) {
            ControlJobStatusAnswer answer;
            FillStatus(answer, job, since, waited);
            call.ReplyObject(answer);
        }

        double SecondsSince(std::chrono::steady_clock::time_point start) {
            return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        }

        void HandleStatus(ControlService& service, ControlCall& call) {
            const std::expected<String, ControlError> id = RequireParamString(call.Params(), "id");
            if (!id) {
                call.Fail(id.error());
                return;
            }
            uint64_t since = 0;
            if (FindParam(call.Params(), "since")) {
                const Optional<int64_t> read = GetParamInt(call.Params(), "since");
                if (!read || *read < 0) {
                    call.Fail(ControlErrors::kInvalidParams, "'since' has to be the `logNext` of an earlier status: an integer, 0 or more");
                    return;
                }
                since = static_cast<uint64_t>(*read);
            }
            double wait = 0.0;
            if (FindParam(call.Params(), "wait")) {
                const Optional<double> read = GetParamNumber(call.Params(), "wait");
                if (!read || *read < 0.0) {
                    call.Fail(ControlErrors::kInvalidParams, "'wait' has to be a number of seconds, 0 or more");
                    return;
                }
                wait = std::min(*read, kMaxJobWaitSeconds);
                if (wait > 0.0 && !call.CanPark()) {
                    call.Fail(ControlErrors::kInvalidParams, "'wait' cannot be used inside a batch: the call would hold the batch back; poll between the calls instead");
                    return;
                }
            }

            ControlJobs& jobs = service.Jobs();
            jobs.Poll();
            const ControlJob* job = jobs.Find(*id);
            if (job == nullptr) {
                call.Fail(kUnknownJobCode, Format("no job '{}': it never existed or it ended long ago and was dropped (job_list names the ones kept)", ShownClientText(*id)));
                return;
            }
            if (wait <= 0.0 || !job->IsRunning()) {
                ReplyStatus(call, *job, since, 0.0);
                return;
            }

            // Looked up again by id each time: a finished job of the registry may be dropped while the call waits
            const auto started = std::chrono::steady_clock::now();
            call.Park(
                wait,
                [&service, jobId = *id] {
                    // Only a frame's end polls the jobs, and the manual clock runs none between steps
                    service.Jobs().Poll();
                    const ControlJob* parked = service.Jobs().Find(jobId);
                    return parked == nullptr || !parked->IsRunning();
                },
                [&service, jobId = *id, since, started](ControlCall& done) {
                    service.Jobs().Poll();
                    const ControlJob* parked = service.Jobs().Find(jobId);
                    if (parked == nullptr) {
                        done.Fail(kUnknownJobCode, "the job was dropped while the call waited");
                        return;
                    }
                    ReplyStatus(done, *parked, since, SecondsSince(started));
                });
        }

        void HandleCancel(ControlService& service, ControlCall& call) {
            const std::expected<String, ControlError> id = RequireParamString(call.Params(), "id");
            if (!id) {
                call.Fail(id.error());
                return;
            }
            const Optional<ControlJobState> state = service.Jobs().Cancel(*id);
            if (!state) {
                call.Fail(kUnknownJobCode, Format("no job '{}'", ShownClientText(*id)));
                return;
            }
            const ControlJob* job = service.Jobs().Find(*id);
            ControlJobCancelAnswer answer;
            answer.id = TextView(StringView(job->GetId()));
            answer.state = StateWord(*state);
            call.ReplyObject(answer);
        }

        void HandleList(ControlService& service, ControlCall& call) {
            service.Jobs().Poll();
            const Vector<const ControlJob*> listed = service.Jobs().List();
            ControlJobListAnswer answer;
            answer.jobs.reserve(listed.size());
            for (const ControlJob* job : listed) {
                ControlJobListItemAnswer& item = answer.jobs.emplace_back();
                item.client = StarterName(*job);
                item.elapsedSeconds = job->GetElapsedSeconds();
                item.fraction = FractionOf(job->GetReading());
                item.id = TextView(StringView(job->GetId()));
                item.kind = TextView(StringView(job->GetKind()));
                item.state = StateWord(job->GetState());
                item.text = TextView(StringView(job->GetReading().text));
            }
            call.ReplyObject(answer);
        }

    }  // namespace

    void RegisterJobsControl(ControlService& service) {
        service.RegisterHandler("job_status", [&service](ControlCall& call) { HandleStatus(service, call); });
        service.RegisterHandler("job_cancel", [&service](ControlCall& call) { HandleCancel(service, call); });
        service.RegisterHandler("job_list", [&service](ControlCall& call) { HandleList(service, call); });

        service.DescribeMethod("job_status",
                               {"The state of a long operation that editor_command started: progress, the lines from `since` on, the result once it ended. With `wait` it answers when the job "
                                "ends or the time is up, and holds back no other call",
                                {{"id", "string", true, "The job id that editor_command answered"},
                                 {"wait", "number", false, Format("Seconds to wait for the end, 0 to {} (default 0: answer at once)", kMaxJobWaitSeconds)},
                                 {"since", "integer", false, "The `logNext` of an earlier status: only the lines from it on"}},
                                /*quiet=*/true});
        service.DescribeMethod("job_cancel",
                               {"Asks a long operation to cancel through its own window's cancel, and answers its state; a job that ended answers its state", {{"id", "string", true, "The job id"}}});
        service.DescribeMethod("job_list", {"The long operations of this run: the running ones first, then the finished, newest first", {}, /*quiet=*/true});
    }

}  // namespace BECore
