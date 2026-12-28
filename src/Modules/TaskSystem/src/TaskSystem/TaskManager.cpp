#include <TaskSystem/MainThreadWake.h>
#include <TaskSystem/TaskManager.h>

namespace BECore {

#if defined(BE_WEB_THREAD_POOL_SIZE)
    // The threaded web build starts its Web Workers before main(): a thread beyond the pool is an error, and the main thread blocks at
    // start-up waiting for the workers. One more than the task system needs is the headroom (cmake/BagiWeb.cmake)
    static_assert(BE_WEB_THREAD_POOL_SIZE >= TaskManager::kMaxWorkerThreads + 1, "BE_WEB_THREAD_POOL_SIZE (cmake/BagiWeb.cmake) must be at least TaskManager::kMaxWorkerThreads + 1");
#endif

    // Every worker has a graph of its own, named by a literal (ThreadPool.cpp)
    static_assert(ThreadPool::kMaxGraphedWorkers >= TaskManager::kMaxWorkerThreads, "ThreadPool::kMaxGraphedWorkers must cover every worker of the task system");

    void TaskManager::Initialize(PassKey<CoreManager>) {
        if (_isInitialized) {
            LOG_WARNING("[TaskManager] Already initialized");
            return;
        }

        _mainThreadId = Thread::CurrentId();
        Detail::MarkMainThread();

#if BE_SINGLE_THREAD
        // No thread at all (the single-thread build, BE_SINGLE_THREAD): background jobs run on the calling thread at submit time,
        // so the start-up WaitAll over the config loads finds them done.
        _threadPool = MakeUnique<ThreadPool>(ThreadPool::InlineTag{});

        _scheduler.Initialize(_threadPool.get());

        LOG_INFO("[TaskManager] Initialized in single-thread mode (inline pool, no worker threads)");
#else
        size_t numThreads = std::min<size_t>(Thread::HardwareConcurrency(), kMaxWorkerThreads);
        if (numThreads < 2) {
            numThreads = 2;
        }

        _threadPool = MakeUnique<ThreadPool>(numThreads);

        _scheduler.Initialize(_threadPool.get());

        LOG_INFO("[TaskManager] Initialized with {} worker threads", numThreads);
#endif
        _isInitialized = true;
    }

    void TaskManager::Update(PassKey<CoreManager>) {
        if (!_isInitialized) {
            return;
        }

        SampleProfilerCounters();

        _scheduler.ProcessDelayedTasks();

        _scheduler.ProcessMainThreadTasks();

        // Single-thread build: the continuations of the background jobs that yielded, for at most the frame budget
        _scheduler.ProcessBackgroundSlices(_frameBudget);
    }

    void TaskManager::AdvanceGameTime(PassKey<CoreManager>, double seconds) {
        if (!_isInitialized) {
            return;
        }

        _scheduler.AdvanceGameTime(seconds);
    }

    void TaskManager::Shutdown(PassKey<CoreManager>) {
        if (!_isInitialized) {
            LOG_WARNING("[TaskManager] Not initialized, skipping shutdown");
            return;
        }

        LOG_INFO("[TaskManager] Shutting down...");

        _scheduler.Shutdown();

        // A job blocked in Wait() on a task that the stopped scheduler can no longer run would hold the join for ever
        Detail::LiveTasks::GetInstance().MarkPoolStopping();

        if (_threadPool) {
            _threadPool->Shutdown();
        }

        // Nothing resumes coroutines any more, so every task that has not finished is stuck for good: cancel it
        // (a Wait() of a thread outside the pool returns) and drop its self-reference (the frame is freed with the last handle).
        Detail::LiveTasks::GetInstance().AbandonAll();

        _threadPool.reset();

        _isInitialized = false;

        LOG_INFO("[TaskManager] Shutdown complete");
    }

    bool TaskManager::IsMainThread() const {
        return Thread::CurrentId() == _mainThreadId;
    }

    size_t TaskManager::GetWorkerCount() const {
        return _threadPool ? _threadPool->GetThreadCount() : 0;
    }

    void TaskManager::ParallelFor(size_t count, size_t minChunk, FunctionRef<void(size_t begin, size_t end)> body) {
        if (!_isInitialized || !_threadPool) {
            if (count > 0) {
                body(0, count);
            }
            return;
        }

        BECore::ParallelFor(*_threadPool, count, minChunk, body);
    }

    void TaskManager::SampleProfilerCounters() {
#if BE_PROFILER
        if (!_isInitialized || Profiler::GetBackend() == nullptr) {
            return;
        }

        const bool inlinePool = _threadPool != nullptr && _threadPool->IsInline();
        if (_threadPool && !inlinePool) {
            _threadPool->SampleProfilerCounters();
        }
        BE_PROFILE_COUNTER("Main thread queue: pending", _scheduler.GetMainThreadQueueSize());
        BE_PROFILE_COUNTER("Delayed tasks: pending", _scheduler.GetDelayedTaskCount());
        if (inlinePool) {
            BE_PROFILE_COUNTER("Cooperative queue: pending", _scheduler.GetBackgroundSliceCount());
        }
#endif
    }

    Optional<double> TaskManager::GetGameSecondsToNextDelay() const {
        const Optional<TaskScheduler::Duration> left = _scheduler.GetNextGameDelay();
        if (!left) {
            return {};
        }
        return std::chrono::duration<double>(*left).count();
    }

    size_t TaskManager::GetPendingTaskCount() const {
        size_t count = 0;
        if (_threadPool) {
            count += _threadPool->GetPendingTaskCount();
        }
        count += _scheduler.GetMainThreadQueueSize();
        count += _scheduler.GetDelayedTaskCount();
        count += _scheduler.GetBackgroundSliceCount();
        return count;
    }

}  // namespace BECore
