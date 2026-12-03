#include <TaskSystem/ThreadPool.h>
#include <thread>

namespace BECore {

#if BE_PROFILER
    namespace {

        // Counter names are string literals (Profiler/CLAUDE.md), so each graphed worker has its own
        constexpr const char* kWorkerBusyCounters[ThreadPool::kMaxGraphedWorkers] = {"Worker 0: busy", "Worker 1: busy", "Worker 2: busy", "Worker 3: busy"};

    }  // namespace
#endif

    ThreadPool::ThreadPool(size_t numThreads) {
        if (numThreads == 0) {
            numThreads = Thread::HardwareConcurrency();
            if (numThreads < 2) {
                numThreads = 2;
            }
        }

        _workerBusy = MakeUnique<std::atomic<bool>[]>(numThreads);

        _queues.reserve(numThreads);
        for (size_t i = 0; i < numThreads; ++i) {
            _queues.push_back(MakeUnique<TaskQueue>());
        }

        _threads.reserve(numThreads);
        for (size_t i = 0; i < numThreads; ++i) {
            _threads.emplace_back(Format("Worker {}", i).c_str(), kWorkerSortBase + static_cast<uint32_t>(i), [this, i] { WorkerLoop(i); });
        }

        LOG_INFO("[ThreadPool] Created with {} threads", numThreads);
    }

    ThreadPool::ThreadPool(InlineTag) : _isInline(true), _inlineThread(Thread::CurrentId()) {
        LOG_INFO("[ThreadPool] Created inline (no worker threads)");
    }

    ThreadPool::~ThreadPool() {
        Shutdown();
    }

    void ThreadPool::Submit(TaskQueue::TaskFunc task) {
        if (_stopped.load(std::memory_order_acquire)) {
            LOG_WARNING("[ThreadPool] Submitting task to stopped pool");
            return;
        }

        if (_isInline) {
            RunInline(std::move(task));
            return;
        }

        size_t index = _nextQueue.fetch_add(1, std::memory_order_relaxed) % _queues.size();
        _queues[index]->Push(std::move(task));
        AnnounceWork();
    }

    void ThreadPool::SubmitToThread(size_t threadIndex, TaskQueue::TaskFunc task) {
        if (_stopped.load(std::memory_order_acquire)) {
            LOG_WARNING("[ThreadPool] Submitting task to stopped pool");
            return;
        }

        if (_isInline) {
            RunInline(std::move(task));
            return;
        }

        if (threadIndex >= _queues.size()) {
            threadIndex = threadIndex % _queues.size();
        }

        _queues[threadIndex]->Push(std::move(task));
        AnnounceWork();
    }

    void ThreadPool::RunShared(size_t maxHelpers, FunctionRef<void()> work) {
        const size_t helpers = std::min(maxHelpers, _threads.size());
        if (helpers == 0 || IsStopped()) {
            work();
            return;
        }

        SharedWork shared{.work = work, .places = helpers};
        {
            LockGuard lock(_sharedMutex);
            shared.next = _sharedWork;
            _sharedWork = &shared;
            _sharedWorkCount.fetch_add(1, std::memory_order_relaxed);
        }
        AnnounceWork(helpers);

        work();

        {
            // Off the list nobody joins any more, so `running` only falls from here
            LockGuard lock(_sharedMutex);
            SharedWork** link = &_sharedWork;
            while (*link != &shared) {
                link = &(*link)->next;
            }
            *link = shared.next;
            _sharedWorkCount.fetch_sub(1, std::memory_order_relaxed);
        }
        while (shared.running.load(std::memory_order_acquire) > 0) {
            std::this_thread::yield();
        }
    }

    ThreadPool::SharedWork* ThreadPool::TryJoinSharedWork() {
        // Relaxed is enough: a worker that misses a new work here read _workEpoch before its announcement, so it does not sleep and looks again
        if (_sharedWorkCount.load(std::memory_order_relaxed) == 0) {
            return nullptr;
        }
        LockGuard lock(_sharedMutex);
        for (SharedWork* shared = _sharedWork; shared != nullptr; shared = shared->next) {
            if (shared->places > 0) {
                --shared->places;
                shared->running.fetch_add(1, std::memory_order_relaxed);
                return shared;
            }
        }
        return nullptr;
    }

    void ThreadPool::AnnounceWork(size_t workersWanted) {
        {
            LockGuard lock(_idleMutex);
            _workEpoch.fetch_add(1, std::memory_order_release);
        }
        for (size_t i = 0; i < workersWanted; ++i) {
            _workAvailable.notify_one();
        }
    }

    void ThreadPool::WaitForWork(uint64_t seenWork) {
        UniqueLock lock(_idleMutex);
        _workAvailable.wait(lock, [&] { return _workEpoch.load(std::memory_order_acquire) != seenWork || _stopped.load(std::memory_order_acquire); });
    }

    void ThreadPool::RunInline(TaskQueue::TaskFunc task) {
        ASSERT(Thread::CurrentId() == _inlineThread, "The inline ThreadPool is used from the thread that created it only");

        if (_drainingInline) {
            // A job is running on this stack: the outer call runs this one after it.
            _inlineQueue.PushBack(std::move(task));
            return;
        }

        _drainingInline = true;
        task();
        while (!_inlineQueue.Empty()) {
            TaskQueue::TaskFunc next = _inlineQueue.PopFront();
            next();
        }
        _drainingInline = false;
    }

    void ThreadPool::Shutdown() {
        if (_stopped.exchange(true, std::memory_order_acq_rel)) {
            return;
        }

        LOG_INFO("[ThreadPool] Shutting down...");

        for (auto& queue : _queues) {
            queue->Stop();
        }

        {
            // The flag is part of the predicate of the idle wait: a worker between that check and the block has to be past it before the notify
            LockGuard lock(_idleMutex);
        }
        _workAvailable.notify_all();

        for (auto& thread : _threads) {
            if (thread.joinable()) {
                thread.join();
            }
        }

        LOG_INFO("[ThreadPool] Shutdown complete");
    }

    size_t ThreadPool::GetPendingTaskCount() const {
        size_t count = _inlineQueue.Size();
        for (const auto& queue : _queues) {
            count += queue->Size();
        }
        return count;
    }

    size_t ThreadPool::GetBusyWorkerCount() const {
        size_t count = 0;
        for (size_t i = 0; i < _threads.size(); ++i) {
            count += _workerBusy[i].load(std::memory_order_relaxed) ? 1 : 0;
        }
        return count;
    }

    void ThreadPool::SampleProfilerCounters() {
#if BE_PROFILER
        if (_isInline || Profiler::GetBackend() == nullptr) {
            return;
        }
        BE_PROFILE_COUNTER("Pool: pending jobs", GetPendingTaskCount());
        BE_PROFILE_COUNTER("Pool: steals", _stealCount.exchange(0, std::memory_order_relaxed));
#endif
    }

    void ThreadPool::SetWorkerBusy(size_t threadIndex, bool busy) {
#if BE_PROFILER
        if (Profiler::GetBackend() != nullptr) {
            // One lock around the flag and the points it moves, so the graphs get their values in the order they were true: two workers
            // that change at the same moment must not leave `Pool: busy workers` at the older value. Taken only while a backend records
            LockGuard lock(_busyReportMutex);
            _workerBusy[threadIndex].store(busy, std::memory_order_relaxed);
            if (threadIndex < kMaxGraphedWorkers) {
                BE_PROFILE_COUNTER(kWorkerBusyCounters[threadIndex], busy ? 1 : 0);
            }
            BE_PROFILE_COUNTER("Pool: busy workers", GetBusyWorkerCount());
            return;
        }
#endif
        _workerBusy[threadIndex].store(busy, std::memory_order_relaxed);
    }

    void ThreadPool::WorkerLoop(size_t threadIndex) {
        SetWorkerBusy(threadIndex, false);  // the first point of the graph of this worker
        TaskQueue::TaskFunc task;
        const auto run = [this, threadIndex](FunctionRef<void()> job) {
            SetWorkerBusy(threadIndex, true);
            {
                BE_PROFILE_SCOPE("Task");
                job();
            }
            SetWorkerBusy(threadIndex, false);
        };

        while (!_stopped.load(std::memory_order_acquire)) {
            const uint64_t seenWork = _workEpoch.load(std::memory_order_acquire);

            // Before the queues: its caller waits for it inside a frame step
            if (SharedWork* shared = TryJoinSharedWork()) {
                run(shared->work);
                // The last touch: the caller's stack frame may be gone right after it
                shared->running.fetch_sub(1, std::memory_order_release);
                continue;
            }

            if (_queues[threadIndex]->TryPop(task)) {
                run(task);
                continue;
            }

            if (TryStealTask(threadIndex, task)) {
                _stealCount.fetch_add(1, std::memory_order_relaxed);
                run(task);
                continue;
            }

            // The wait is a zone, so a trace tells an idle worker from a busy one
            BE_PROFILE_SCOPE("Idle");
            WaitForWork(seenWork);
        }

        // A job queued before the stop still runs
        while (_queues[threadIndex]->TryPop(task)) {
            run(task);
        }
    }

    bool ThreadPool::TryStealTask(size_t thiefIndex, TaskQueue::TaskFunc& task) {
        size_t numQueues = _queues.size();

        for (size_t i = 1; i < numQueues; ++i) {
            size_t victimIndex = (thiefIndex + i) % numQueues;
            if (_queues[victimIndex]->TrySteal(task)) {
                return true;
            }
        }

        return false;
    }

}  // namespace BECore
