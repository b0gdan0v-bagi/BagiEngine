#pragma once

#include <BECore/Threading/ConditionVariable.h>
#include <BECore/Threading/Mutex.h>
#include <BECore/Threading/Thread.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <TaskSystem/MoveRing.h>
#include <TaskSystem/TaskQueue.h>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /**
     * Worker threads with a queue each; a worker with an empty queue steals from the others, and an idle worker is woken by a job of any
     * queue, so a job never waits behind a long one while a worker is free. Submit is thread-safe.
     *
     * @example
     * ThreadPool pool(4);
     * pool.Submit([] { DoWork(); });
     *
     * Inline mode (ThreadPool(InlineTag{})): no thread is created; Submit runs the job on the calling
     * thread. It is the pool of a single-thread build (BE_SINGLE_THREAD, the browser) and is single-thread
     * by definition: it must be used from one thread only.
     */
    class ThreadPool {
        /// Work that workers join while its owner offers it (RunShared, Fork): it lives in the owner's memory, on the list of the pool while places are left
        struct SharedWork {
            FunctionRef<void()> work;
            size_t places = 0;               // workers that may still join; under _sharedMutex. On the list exactly while not 0
            std::atomic<size_t> running{0};  // workers inside `work`; grows under _sharedMutex only
            SharedWork* next = nullptr;      // under _sharedMutex
        };

    public:
        /**
         * One piece of work of its owner, forked to the workers of a pool and joined later (Fork, Join). It references its callable, so
         * both stay alive and unmoved from a Fork until its Join has returned.
         *
         * @example
         * auto job = [&] { BuildTree(); };
         * ThreadPool::ForkedWork forked(job);
         * pool.Fork(forked);
         * Simulate();
         * pool.Join(forked);
         */
        class ForkedWork {
        public:
            /** @param work referenced, not copied, so a temporary does not bind */
            template <typename TWork>
            explicit ForkedWork(TWork& work) : _shared{.work = work} {}

            ~ForkedWork();

            ForkedWork(const ForkedWork&) = delete;
            ForkedWork& operator=(const ForkedWork&) = delete;
            ForkedWork(ForkedWork&&) = delete;
            ForkedWork& operator=(ForkedWork&&) = delete;

        private:
            friend class ThreadPool;

            SharedWork _shared;
            bool _forked = false;  // the owner's side only: no worker reads it
        };

        /// Selects the inline mode (see the class comment).
        struct InlineTag {};

        /// Workers that get a profiler graph of their own (`Worker n: busy`, named by literals): TaskManager::kMaxWorkerThreads must not exceed it
        static constexpr size_t kMaxGraphedWorkers = 4;
        /// The place of worker n in the list of threads of a trace: kWorkerSortBase + n (the main thread is 0, the control threads 200 and up)
        static constexpr uint32_t kWorkerSortBase = 100;

        /** @param numThreads 0 = hardware_concurrency (at least 2). */
        explicit ThreadPool(size_t numThreads = 0);

        /**
         * Creates an inline pool: GetThreadCount() is 0 and Submit / SubmitToThread run the job at once on
         * the calling thread, so a job is done when Submit returns. The one exception is a job submitted
         * while another inline job runs on this stack: it is queued and the outer call runs it (FIFO)
         * before it returns, so the recursion stays bounded.
         */
        explicit ThreadPool(InlineTag);

        ~ThreadPool();

        ThreadPool(const ThreadPool&) = delete;
        ThreadPool& operator=(const ThreadPool&) = delete;
        ThreadPool(ThreadPool&&) = delete;
        ThreadPool& operator=(ThreadPool&&) = delete;

        /** Round-robin over the worker queues; dropped with a warning once stopped. Inline pool: runs the job at once. */
        void Submit(TaskQueue::TaskFunc task);

        /** Like Submit, into the queue of one worker (the index wraps around the worker count); the others may still steal it. For tests. */
        void SubmitToThread(size_t threadIndex, TaskQueue::TaskFunc task);

        /**
         * Runs @p work on the calling thread and, at the same time, on up to @p maxHelpers workers that are free before the caller is done. Returns when the caller's
         * own run and every run a worker began are over; a worker that comes later finds nothing. So @p work is a loop that claims pieces until none is left.
         * Queues no job and allocates nothing, however late the workers are. Inline or stopped pool: the calling thread only.
         */
        void RunShared(size_t maxHelpers, FunctionRef<void()> work);

        /**
         * Offers the work of @p forked to the workers and returns at once: one free worker is woken, and a worker takes it before the jobs
         * of the queues. Queues no job and allocates nothing.
         *
         * - The work of each Fork runs exactly once: on one worker, or inside Join on the joining thread when no worker has taken it by then.
         *   So a pool whose workers are all busy, a Join from a pool job, an inline pool, a pool without workers and a stopped pool all finish.
         * - The work may start as late as inside Join, so it must not wait for anything its owner does after calling Join, and the owner
         *   must not call Join while holding a lock the work takes.
         * - One Join per Fork. Until it returns, the pool, @p forked and its callable stay alive and @p forked is not forked again.
         *   Several forks may be joined in any order.
         */
        void Fork(ForkedWork& forked);

        /**
         * Returns when the work of the last Fork of @p forked is over and the pool no longer touches the object, which may then be forked
         * again or destroyed. Runs the work here when no worker took it; while a worker runs it, yields, and never sleeps on a lock or a
         * condition variable.
         */
        void Join(ForkedWork& forked);

        /** Idempotent. Joins the workers, each of which first runs what is left in its own queue. */
        void Shutdown();

        /// Whether the calling thread is a worker of some pool, so that blocking it takes the worker from the queues. Never true for an inline pool, whose jobs run on their caller
        [[nodiscard]] static bool IsWorkerThread() noexcept;

        [[nodiscard]] bool IsStopped() const {
            return _stopped.load(std::memory_order_acquire);
        }

        [[nodiscard]] bool IsInline() const {
            return _isInline;
        }

        /// Inline pool: true while a job runs on this stack (from the start of the outermost Submit until it returns, the jobs queued by it included). Always false on a
        /// worker pool. Read from the one thread of an inline pool only.
        [[nodiscard]] bool IsRunningInlineJob() const {
            return _drainingInline;
        }

        [[nodiscard]] size_t GetThreadCount() const {
            return _threads.size();
        }

        [[nodiscard]] size_t GetPendingTaskCount() const;

        [[nodiscard]] size_t GetBusyWorkerCount() const;

        /**
         * Sends the pending-job and steal counters to the profiler (the steals since the last call). Not for an inline
         * pool. The busy graphs are not sampled: each worker reports them itself when it starts or ends a job.
         * Does nothing without a profiler backend.
         */
        void SampleProfilerCounters();

    private:
        void RunInline(TaskQueue::TaskFunc task);
        void WorkerLoop(size_t threadIndex);
        void AnnounceWork(size_t workersWanted = 1);
        /// Lists @p shared with room for @p places workers and wakes as many
        void OfferShared(SharedWork& shared, size_t places);
        /// No worker joins @p shared from here on. Returns the places nobody had taken
        size_t RetractShared(SharedWork& shared);
        /// Yields until the workers that joined a retracted @p shared have left it
        static void AwaitRunners(const SharedWork& shared);
        SharedWork* TryJoinSharedWork();
        void UnlinkSharedWork(const SharedWork& shared);  // under _sharedMutex
        void WaitForWork(uint64_t seenWork);
        void SetWorkerBusy(size_t threadIndex, bool busy);
        bool TryStealTask(size_t thiefIndex, TaskQueue::TaskFunc& task);

        Vector<Thread> _threads;
        Vector<UniquePtr<TaskQueue>> _queues;
        std::atomic<bool> _stopped{false};
        std::atomic<size_t> _nextQueue{0};

        // Moves after every push and every new shared work, under _idleMutex: a worker that read it before looking for work cannot sleep through what it did not see
        std::atomic<uint64_t> _workEpoch{0};
        Mutex _idleMutex{BE_LOCK_SITE("Pool idle")};
        ConditionVariable _workAvailable;

        // The offered works that still have places, the newest first. The count lets a worker pass an empty list without the lock
        Mutex _sharedMutex{BE_LOCK_SITE("Pool shared work")};
        SharedWork* _sharedWork = nullptr;
        std::atomic<size_t> _sharedWorkCount{0};

        // One flag per worker (written by that worker, read by GetBusyWorkerCount) and the jobs taken from another worker's queue since the last sample
        UniquePtr<std::atomic<bool>[]> _workerBusy;
        Mutex _busyReportMutex{BE_LOCK_SITE("Pool busy report")};  // orders the busy graphs of the workers (only while a profiler backend records)
        std::atomic<uint64_t> _stealCount{0};

        // Inline mode only. One thread uses the pool, so no lock.
        bool _isInline = false;
        bool _drainingInline = false;
        Thread::Id _inlineThread;
        Detail::MoveRing<TaskQueue::TaskFunc> _inlineQueue;
    };

}  // namespace BECore
