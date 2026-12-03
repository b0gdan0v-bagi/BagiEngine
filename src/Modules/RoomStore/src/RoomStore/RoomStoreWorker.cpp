#include "RoomStoreWorker.h"

#include <BECore/Memory/MemTag.h>
#include <RoomStore/RoomStoreRun.h>

// No log line of this file holds an account id, a record or the address of the database: operation, error and counts only (the messages of a
// store keep to the same rule, IRoomStore)

namespace BECore {

    namespace {

        constexpr StringView kLogName = "Room store";
        constexpr uint32_t kThreadOrder = 214;  // below the threads of the room server in a trace

    }  // namespace

    RoomStoreWorker::RoomStoreWorker(IRoomStore& store, const SeatedGameRegistry& registry, RoomStoreWorkerSettings settings, MoveOnlyFunction<void()> wake)
        : _store(store), _registry(registry), _settings(settings), _wake(std::move(wake)) {
        _thread = Thread("Room store", kThreadOrder, [this] { Run(); });
    }

    RoomStoreWorker::~RoomStoreWorker() {
        Stop();
    }

    void RoomStoreWorker::Submit(RoomRecordRequest request) {
        const bool apply = request.op == RoomRecordOp::Apply;
        bool taken = false;
        {
            LockGuard lock(_mutex);
            size_t& waiting = apply ? _waitingApplies : _waitingLookups;
            const size_t most = apply ? _settings.maxWaitingApplies : _settings.maxWaitingLookups;
            // A lookup behind a match that waits for another try would either overtake it or wait for as long as the storage is down
            taken = !_stopping && waiting < most && (apply || !_blocked);
            if (taken) {
                ++waiting;
                _queue.push_back(std::move(request));
            } else {
                _results.push_back(MakeFailedRecordResult(request));
            }
        }
        if (taken) {
            _changed.notify_all();
            return;
        }
        if (apply) {
            LOG_ERROR("{}: a match is dropped, the queue takes no more", kLogName);
        }
        Wake();
    }

    void RoomStoreWorker::Drain(Vector<RoomRecordResult>& out) {
        out.clear();
        LockGuard lock(_mutex);
        if (!_results.empty()) {
            out.swap(_results);
        }
    }

    void RoomStoreWorker::Stop() {
        if (!_thread.joinable()) {
            return;
        }
        {
            LockGuard lock(_mutex);
            _stopping = true;
            _drainEnd = std::chrono::steady_clock::now() + _settings.drainTime;
            // Nobody is left to read for
            FailWaitingLookups(false);
        }
        _changed.notify_all();
        _thread.join();
    }

    void RoomStoreWorker::Run() {
        BE_MEM_TAG(Network);
        // So that a database that cannot be used shows in the log at the start, not at the first match
        const auto opened = _store.Open();
        NoteStorage("Open", opened ? nullptr : &opened.error());

        RoomRecordRequest request;
        while (TakeNext(request)) {
            if (request.op == RoomRecordOp::Apply) {
                RunApply(request);
            } else {
                RunLookup(request);
            }
        }
        GiveUp();
    }

    bool RoomStoreWorker::TakeNext(RoomRecordRequest& out) {
        UniqueLock lock(_mutex);
        _changed.wait(lock, [this] { return _stopping || !_queue.empty(); });
        if (_queue.empty() || (_stopping && std::chrono::steady_clock::now() >= _drainEnd)) {
            return false;
        }
        out = std::move(_queue.front());
        _queue.pop_front();
        if (out.op != RoomRecordOp::Apply) {
            --_waitingLookups;
        }
        return true;
    }

    void RoomStoreWorker::RunApply(const RoomRecordRequest& request) {
        std::chrono::milliseconds delay = _settings.retryDelay;
        bool draining = false;
        for (int tries = 1;; ++tries) {
            RoomStoreRun run;
            {
                BE_PROFILE_SCOPE("Room store");
                run = RunRoomRecordRequest(_store, _registry, request);
            }
            NoteStorage(EnumUtils<RoomRecordOp>::ToString(request.op), run.result.ok ? nullptr : &run.error);
            if (run.result.ok) {
                Finish(std::move(run.result), false);
                return;
            }
            if (run.error.code != RoomStoreErrors::kStorageUnavailable) {
                LOG_ERROR("{}: a match is dropped ({}: {})", kLogName, run.error.code, run.error.message);
                Finish(std::move(run.result), false);
                return;
            }
            if (tries >= _settings.maxApplyTries) {
                LOG_ERROR("{}: a match is dropped after {} tries", kLogName, tries);
                Finish(std::move(run.result), false);
                return;
            }
            Block();
            if (!WaitForRetry(delay, draining)) {
                Finish(std::move(run.result), true);
                return;
            }
        }
    }

    void RoomStoreWorker::RunLookup(const RoomRecordRequest& request) {
        RoomStoreRun run;
        {
            BE_PROFILE_SCOPE("Room store");
            run = RunRoomRecordRequest(_store, _registry, request);
        }
        NoteStorage(EnumUtils<RoomRecordOp>::ToString(request.op), run.result.ok ? nullptr : &run.error);
        const bool lost = !run.result.ok && request.op == RoomRecordOp::Delete;
        Finish(std::move(run.result), lost);
    }

    void RoomStoreWorker::Block() {
        bool answered = false;
        {
            LockGuard lock(_mutex);
            if (_blocked) {
                return;
            }
            _blocked = true;
            const size_t before = _results.size();
            FailWaitingLookups(true);
            answered = _results.size() != before;
        }
        if (answered) {
            Wake();
        }
    }

    bool RoomStoreWorker::WaitForRetry(std::chrono::milliseconds& delay, bool& draining) {
        UniqueLock lock(_mutex);
        if (!_stopping) {
            if (!_changed.wait_for(lock, delay, [this] { return _stopping; })) {
                delay = std::min(delay * 2, _settings.maxRetryDelay);
                return true;
            }
        }
        if (!draining) {
            // Stop() has come: the next try is at once, and a long delay that had built up does not eat the drain time
            draining = true;
            delay = _settings.retryDelay;
            return true;
        }
        const auto next = std::chrono::steady_clock::now() + delay;
        if (next >= _drainEnd) {
            return false;
        }
        _changed.wait_until(lock, next, [] { return false; });
        delay = std::min(delay * 2, _settings.maxRetryDelay);
        return true;
    }

    void RoomStoreWorker::Finish(RoomRecordResult result, bool lost) {
        {
            LockGuard lock(_mutex);
            if (result.op == RoomRecordOp::Apply) {
                --_waitingApplies;
                _blocked = false;
            }
            // A write that fails while the server runs is told to whoever asked; during Stop() nobody hears it
            _lostWrites += lost && _stopping ? 1 : 0;
            _results.push_back(std::move(result));
        }
        Wake();
    }

    void RoomStoreWorker::FailWaitingLookups(bool deletionsToo) {
        // A turn of the whole queue: what stays goes to the back in the order it had
        for (size_t left = _queue.size(); left > 0; --left) {
            RoomRecordRequest request = std::move(_queue.front());
            _queue.pop_front();
            const bool fails = request.op == RoomRecordOp::Read || (request.op == RoomRecordOp::Delete && deletionsToo);
            if (!fails) {
                _queue.push_back(std::move(request));
                continue;
            }
            --_waitingLookups;
            _lostWrites += request.op == RoomRecordOp::Delete && _stopping ? 1 : 0;
            _results.push_back(MakeFailedRecordResult(request));
        }
    }

    void RoomStoreWorker::GiveUp() {
        size_t lost = 0;
        {
            LockGuard lock(_mutex);
            // Stop() has failed the reads and Submit() takes nothing, so only writes are left
            while (!_queue.empty()) {
                _results.push_back(MakeFailedRecordResult(_queue.front()));
                _queue.pop_front();
                ++_lostWrites;
            }
            _waitingApplies = 0;
            _waitingLookups = 0;
            lost = _lostWrites;
        }
        if (lost > 0) {
            LOG_ERROR("{}: stopped with {} writes not stored", kLogName, lost);
        }
    }

    void RoomStoreWorker::NoteStorage(StringView operation, const ControlError* error) {
        if (!error) {
            if (_storageFailing) {
                LOG_INFO("{}: the storage answers again", kLogName);
                _storageFailing = false;
            }
            return;
        }
        if (error->code == RoomStoreErrors::kStorageUnavailable && !_storageFailing) {
            LOG_WARNING("{}: the storage failed at {} ({}: {})", kLogName, operation, error->code, error->message);
            _storageFailing = true;
        }
    }

    void RoomStoreWorker::Wake() {
        if (_wake) {
            _wake();
        }
    }

}  // namespace BECore
