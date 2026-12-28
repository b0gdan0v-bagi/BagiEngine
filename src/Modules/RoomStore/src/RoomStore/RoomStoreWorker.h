#pragma once

#include <Apps/SeatedGameRegistry.h>
#include <BECore/Threading/ConditionVariable.h>
#include <BECore/Threading/Mutex.h>
#include <BECore/Threading/Thread.h>
#include <BECore/Time/Backoff.h>
#include <BECore/Types/Fifo.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <RoomStore/IRoomStore.h>
#include <Rooms/RoomRecords.h>
#include <chrono>
#include <cstddef>

namespace BECore {

    /// The times and bounds of a RoomStoreWorker; the defaults are what a server runs with (`.claude/rules/rooms-records.md`, "Storage")
    struct RoomStoreWorkerSettings {
        /// The wait after the first try of a match that the storage failed; each further one is twice as long, up to `maxRetryDelay`
        std::chrono::milliseconds retryDelay{1000};
        std::chrono::milliseconds maxRetryDelay{30'000};
        /// A match is dropped after this many tries that the storage failed
        int maxApplyTries = 100;
        /// Matches that may wait, the one being stored included; one more is dropped
        size_t maxWaitingApplies = 256;
        /// Reads and deletions that may wait; one more is answered as failed. Above what the connections of a full server wait for, so only a store
        /// that is slower than its clients come back meets it
        size_t maxWaitingLookups = 1024;
        /// How long Stop() goes on writing what waits
        std::chrono::milliseconds drainTime{5000};
    };

    /**
     * @brief The record requests of a hub run on a thread of their own, in the order they come, so that a slow or lost database stalls nobody.
     *
     * Every request taken by Submit() gives one result. A match the storage failed stays first and is tried again; while it waits, every read and
     * deletion is answered as failed without being run, so that nothing overtakes an unsaved match.
     */
    class RoomStoreWorker {
    public:
        /**
         * @brief Starts the thread, which opens the store first.
         *
         * @param store Outlives the worker, and nobody else calls it meanwhile.
         * @param registry Where the record rules are; outlives the worker and does not change.
         * @param wake Optional: called when Drain() has something, from the worker's thread or from inside Submit(). It only signals: it must not
         * call back into the worker.
         */
        RoomStoreWorker(IRoomStore& store, const SeatedGameRegistry& registry, RoomStoreWorkerSettings settings, MoveOnlyFunction<void()> wake);
        /// Stop()
        ~RoomStoreWorker();

        RoomStoreWorker(const RoomStoreWorker&) = delete;
        RoomStoreWorker& operator=(const RoomStoreWorker&) = delete;

        /// Takes a request and returns without waiting for the store
        void Submit(RoomRecordRequest request);

        /// Replaces what @p out holds with the results that are ready, oldest first; those of the requests that succeeded are in the order of the
        /// requests. Allocates nothing when none is ready
        void Drain(Vector<RoomRecordResult>& out);

        /**
         * @brief Writes what waits for at most `drainTime`, joins the thread and logs how many writes were lost. Waiting reads are answered as
         * failed at once. A call of the store that is running is waited for, whatever the time. Safe to call twice; after it Submit() fails
         * everything and Drain() gives what is left
         */
        void Stop();

    private:
        void Run();
        /// The next request, once there is one; false when the thread has to end
        [[nodiscard]] bool TakeNext(RoomRecordRequest& out);
        /// A match: tried until it is stored, refused for good, out of tries or out of drain time
        void RunApply(const RoomRecordRequest& request);
        /// A read or a deletion: tried once
        void RunLookup(const RoomRecordRequest& request);
        /// From the first failed try of a match until it leaves: fails the lookups that wait, and Submit() fails the new ones
        void Block();
        /// Waits for the time of the next try; false when the drain time ends before it. @p draining remembers that the delays have started over
        /// for Stop()
        [[nodiscard]] bool WaitForRetry(Backoff<std::chrono::milliseconds>& backoff, bool& draining);
        /// Hands over the result of the request that was running; @p lost says that it was a write Stop() could not make
        void Finish(RoomRecordResult result, bool lost);
        /// Answers the waiting reads, and with @p deletionsToo the waiting deletions, as failed; the rest keeps its order. With `_mutex` held
        void FailWaitingLookups(bool deletionsToo);
        /// Fails what is still queued when the thread ends, and logs what was lost
        void GiveUp();
        /// Logs when the storage starts to fail and when it answers again (the worker's thread); @p error is null for a call that succeeded
        void NoteStorage(StringView operation, const ControlError* error);
        void Wake();

        IRoomStore& _store;
        const SeatedGameRegistry& _registry;
        const RoomStoreWorkerSettings _settings;
        const MoveOnlyFunction<void()> _wake;

        Mutex _mutex{BE_LOCK_SITE("Room store queue")};  // guards everything down to _lostWrites
        ConditionVariable _changed;                      // the thread waits here for a request, the next try or Stop()
        Fifo<RoomRecordRequest> _queue;                  // what waits; the request that is running is not in it
        Vector<RoomRecordResult> _results;
        size_t _waitingApplies = 0;  // the running one included
        size_t _waitingLookups = 0;  // in the queue
        bool _blocked = false;       // the running match has failed and waits for another try
        bool _stopping = false;
        std::chrono::steady_clock::time_point _drainEnd;  // valid while _stopping
        size_t _lostWrites = 0;

        bool _storageFailing = false;  // the worker's thread only
        Thread _thread;                // last: it uses the members above
    };

}  // namespace BECore
