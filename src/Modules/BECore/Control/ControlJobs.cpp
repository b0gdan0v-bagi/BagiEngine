#include "ControlJobs.h"

#include <BECore/Text/Utf8.h>
#include <EASTL/sort.h>

namespace BECore {

    namespace {

        void AssignCut(String& out, StringView text) {
            const StringView cut = Utf8::CutToBytes(text, kMaxJobLineBytes);
            out.assign(cut.data(), cut.size());
        }

        void CutInPlace(String& text) {
            text.resize(Utf8::CutToBytes(text, kMaxJobLineBytes).size());
        }

    }  // namespace

    String ControlJob::GetStarterName() const {
        return _client.Get() != nullptr ? _client->GetAuthorName() : String("engine");
    }

    double ControlJob::GetElapsedSeconds() const {
        const std::chrono::steady_clock::time_point end = IsRunning() ? std::chrono::steady_clock::now() : _ended;
        return std::chrono::duration<double>(end - _started).count();
    }

    ControlJobKindHandle::~ControlJobKindHandle() {
        Reset();
    }

    ControlJobKindHandle::ControlJobKindHandle(ControlJobKindHandle&& other) noexcept : _link(std::move(other._link)), _token(std::exchange(other._token, 0)) {}

    ControlJobKindHandle& ControlJobKindHandle::operator=(ControlJobKindHandle&& other) noexcept {
        if (this != &other) {
            Reset();
            _link = std::move(other._link);
            _token = std::exchange(other._token, 0);
        }
        return *this;
    }

    void ControlJobKindHandle::Reset() {
        if (_token != 0 && _link && _link->jobs != nullptr) {
            _link->jobs->Unregister(_token);
        }
        _link.Reset();
        _token = 0;
    }

    ControlJobs::ControlJobs() : _link(New<ControlJobsLink>()) {
        _link->jobs = this;
    }

    ControlJobs::~ControlJobs() {
        _link->jobs = nullptr;
    }

    ControlJobKindHandle ControlJobs::RegisterKind(StringView name, IControlJobKind& kind) {
        if (const KindEntry* same = FindKind(name)) {
            Unregister(same->token);
        }
        const uint64_t token = _nextToken++;
        _kinds.push_back(KindEntry{token, String(name), &kind});
        return ControlJobKindHandle(_link, token);
    }

    ControlJobs::KindEntry* ControlJobs::FindKind(StringView name) {
        for (KindEntry& entry : _kinds) {
            if (StringView(entry.name) == name) {
                return &entry;
            }
        }
        return nullptr;
    }

    ControlJobs::KindEntry* ControlJobs::FindKindByToken(uint64_t token) {
        for (KindEntry& entry : _kinds) {
            if (entry.token == token) {
                return &entry;
            }
        }
        return nullptr;
    }

    void ControlJobs::Unregister(uint64_t token) {
        // The kind may be half destroyed already: a job keeps the last reading it took and is not read again
        for (UniquePtr<ControlJob>& job : _jobs) {
            if (job->_kindToken == token && job->IsRunning()) {
                End(*job, ControlJobState::Cancelled, {});
            }
        }
        for (size_t i = 0; i < _kinds.size(); ++i) {
            if (_kinds[i].token == token) {
                _kinds.erase(_kinds.begin() + static_cast<ptrdiff_t>(i));
                break;
            }
        }
        DropOldFinished();
    }

    Optional<uint64_t> ControlJobs::GetOperation(StringView kindName) const {
        for (const KindEntry& entry : _kinds) {
            if (StringView(entry.name) == kindName) {
                return entry.kind->GetOperation();
            }
        }
        return std::nullopt;
    }

    Optional<String> ControlJobs::Adopt(StringView kindName, IntrusivePtr<ControlClient> client, uint64_t operationBefore) {
        KindEntry* const entry = FindKind(kindName);
        if (entry == nullptr) {
            return std::nullopt;
        }
        const uint64_t operation = entry->kind->GetOperation();
        if (operation == operationBefore) {
            return std::nullopt;
        }
        for (const UniquePtr<ControlJob>& existing : _jobs) {
            if (existing->_kindToken == entry->token && existing->_operation == operation) {
                return existing->_id;
            }
        }

        auto job = MakeUnique<ControlJob>();
        job->_id = Format("{}-{}", kindName, ++_serial);
        job->_kindName = String(kindName);
        job->_kindToken = entry->token;
        job->_operation = operation;
        job->_client = std::move(client);
        job->_started = std::chrono::steady_clock::now();
        const String id = job->_id;
        LOG_INFO("Job {} started by {}", id, job->GetStarterName());
        ControlJob& made = *job;
        _jobs.push_back(std::move(job));
        PollJob(made);  // an operation that ended within its first frame ends here
        DropOldFinished();
        return id;
    }

    const ControlJob* ControlJobs::Find(StringView id) const {
        for (const UniquePtr<ControlJob>& job : _jobs) {
            if (StringView(job->_id) == id) {
                return job.get();
            }
        }
        return nullptr;
    }

    bool ControlJobs::HasRunningJob() const {
        for (const UniquePtr<ControlJob>& job : _jobs) {
            if (job->IsRunning()) {
                return true;
            }
        }
        return false;
    }

    Vector<const ControlJob*> ControlJobs::List() const {
        Vector<const ControlJob*> listed;
        for (size_t i = _jobs.size(); i > 0; --i) {
            if (_jobs[i - 1]->IsRunning()) {
                listed.push_back(_jobs[i - 1].get());
            }
        }
        const size_t running = listed.size();
        for (const UniquePtr<ControlJob>& job : _jobs) {
            if (!job->IsRunning()) {
                listed.push_back(job.get());
            }
        }
        eastl::sort(listed.begin() + static_cast<ptrdiff_t>(running), listed.end(), [](const ControlJob* a, const ControlJob* b) { return a->_endSerial > b->_endSerial; });
        return listed;
    }

    void ControlJobs::Poll() {
        bool ended = false;
        for (size_t i = 0; i < _jobs.size(); ++i) {
            if (_jobs[i]->IsRunning()) {
                PollJob(*_jobs[i]);
                ended = ended || !_jobs[i]->IsRunning();
            }
        }
        if (ended) {
            DropOldFinished();
        }
    }

    Optional<ControlJobState> ControlJobs::Cancel(StringView id) {
        for (const UniquePtr<ControlJob>& slot : _jobs) {
            if (StringView(slot->_id) != id) {
                continue;
            }
            // The job, not its slot: DropOldFinished, or a kind that starts a job from inside Cancel, moves the slots
            ControlJob& job = *slot;
            if (job.IsRunning()) {
                if (!job._cancelAsked) {
                    job._cancelAsked = true;
                    KindEntry* const entry = FindKindByToken(job._kindToken);
                    // Not once another run took the kind's place: its Cancel() would stop that run, which is another job's or the person's
                    if (entry != nullptr && entry->kind->GetOperation() == job._operation) {
                        entry->kind->Cancel();
                    }
                }
                PollJob(job);
                DropOldFinished();
            }
            return job.GetState();
        }
        return std::nullopt;
    }

    void ControlJobs::PollJob(ControlJob& job) {
        KindEntry* const entry = FindKindByToken(job._kindToken);
        if (entry == nullptr) {
            End(job, ControlJobState::Cancelled, {});
            return;
        }
        IControlJobKind& kind = *entry->kind;
        if (kind.GetOperation() != job._operation) {
            // Another operation took the kind's place before this one was seen to end: what became of it is unknown
            End(job, ControlJobState::Failed, "replaced by another run");
            return;
        }

        const bool running = kind.IsRunning();
        job._reading.Clear();
        kind.Read(job._reading);
        CutInPlace(job._reading.text);
        CutInPlace(job._reading.error);
        ReadLines(job, kind);
        if (!running && job._reading.state == ControlJobState::Running) {
            job._reading.state = ControlJobState::Failed;  // the kind ended it and did not say how
            if (job._reading.error.empty()) {
                job._reading.error = "the operation ended without a result";
            }
        }
        if (job._reading.state != ControlJobState::Running) {
            End(job, job._reading.state, {});
        }
    }

    void ControlJobs::ReadLines(ControlJob& job, IControlJobKind& kind) {
        for (;;) {
            _chunk.clear();
            const ControlJobLineWindow window = kind.ReadLines(job._nextLine, kMaxJobKeptLines, _chunk);
            const uint64_t start = std::max(job._nextLine, window.oldest);
            if (start != job._nextLine) {
                job._lines.clear();  // the kind dropped lines this job had not read: the tail stays contiguous
                job._firstLine = start;
                job._nextLine = start;
            }
            if (_chunk.empty()) {
                return;
            }
            if (job._lines.empty()) {
                job._firstLine = start;
            }
            for (ControlJobLine& line : _chunk) {
                CutInPlace(line.text);
                CutInPlace(line.kind);
                job._lines.push_back(std::move(line));
            }
            job._nextLine = start + _chunk.size();
            if (job._lines.size() > kMaxJobKeptLines) {
                const size_t surplus = job._lines.size() - kMaxJobKeptLines;
                job._lines.erase(job._lines.begin(), job._lines.begin() + static_cast<ptrdiff_t>(surplus));
                job._firstLine += surplus;
            }
            if (job._nextLine >= window.next) {
                return;
            }
        }
    }

    void ControlJobs::End(ControlJob& job, ControlJobState state, StringView error) {
        job._reading.state = state;
        if (!error.empty()) {
            AssignCut(job._reading.error, error);
        }
        job._ended = std::chrono::steady_clock::now();
        job._endSerial = ++_endSerial;
        LOG_INFO("Job {} ended: {}", job._id, EnumUtils<ControlJobState>::ToString(state));
    }

    void ControlJobs::DropOldFinished() {
        for (;;) {
            size_t finished = 0;
            size_t oldest = _jobs.size();
            for (size_t i = 0; i < _jobs.size(); ++i) {
                if (_jobs[i]->IsRunning()) {
                    continue;
                }
                ++finished;
                if (oldest == _jobs.size() || _jobs[i]->_endSerial < _jobs[oldest]->_endSerial) {
                    oldest = i;
                }
            }
            if (finished <= kMaxFinishedJobs) {
                return;
            }
            _jobs.erase(_jobs.begin() + static_cast<ptrdiff_t>(oldest));
        }
    }

}  // namespace BECore
