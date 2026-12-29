#include <BECore/Assert/AssertEvent.h>
#include <BECore/GameManager/CoreManager.h>
#include <Common/AssertBridge.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/SharedPtr.h>
#include <Common/Wait.h>
#include <TaskSystem/Awaitables.h>
#include <TaskSystem/CancellationToken.h>
#include <TaskSystem/LiveTasks.h>
#include <TaskSystem/Task.h>
#include <TaskSystem/TaskGroup.h>
#include <TaskSystem/TaskHandle.h>
#include <TaskSystem/TaskManager.h>
#include <TaskSystem/TaskQueue.h>
#include <TaskSystem/TaskScheduler.h>
#include <TaskSystem/ThreadPool.h>
#include <chrono>
#include <thread>

namespace BECore::Tests {

    // A handle is not awaitable: nothing would resume a coroutine suspended on it. Wait() blocks, a Task<T> is awaited directly.
    template <typename THandle>
    concept AwaitableHandle = requires(THandle & handle) {
        handle.await_ready();
    };

    static_assert(!AwaitableHandle<TaskHandleBase>);
    static_assert(!AwaitableHandle<TaskHandle<int>>);
    static_assert(AwaitableHandle<Task<int>>);  // guards the concept itself: a Task is awaited directly

    TEST(TaskSystemTest, CompileTimeChecks) {}

    namespace {

        Task<void> SimpleVoidTask() {
            co_return;
        }

        Task<int> SimpleIntTask(int value) {
            co_return value * 2;
        }

        Task<int> NestedTask() {
            auto resultA = co_await SimpleIntTask(10);
            auto resultB = co_await SimpleIntTask(20);

            // On error return 0 (real code needs proper error handling)
            if (!resultA.has_value() || !resultB.has_value()) {
                co_return 0;
            }

            co_return* resultA + *resultB;
        }

        /// Spins until @p gate opens, then raises @p finished. Lets a test hold a task "running" on a worker
        /// for exactly as long as it needs, with no sleeps.
        Task<void> GatedTask(std::atomic<bool>& gate, std::atomic<bool>& finished) {
            while (!gate.load(std::memory_order_acquire)) {
                std::this_thread::yield();
            }
            finished.store(true, std::memory_order_release);
            co_return;
        }

        Task<void> FlagTask(std::atomic<bool>& ran) {
            ran.store(true, std::memory_order_release);
            co_return;
        }

        /// Starts @p task on @p pool. The pool must be destroyed before the returned handle: the queued lambda
        /// keeps a raw pointer, exactly like TaskManager::Run.
        IntrusivePtr<TaskHandle<void>> StartOnPool(ThreadPool& pool, Task<void> task) {
            auto handle = New<TaskHandle<void>>(std::move(task));
            auto* rawHandle = handle.Get();
            pool.Submit([rawHandle]() { rawHandle->Start(); });
            return handle;
        }

        /// Runs handle->Wait() on its own thread so that a Wait() that never returns fails the test instead of
        /// hanging it. The thread owns its references, so a stuck one can be detached without dangling.
        struct AsyncWaiter {
            explicit AsyncWaiter(IntrusivePtr<TaskHandle<void>> handle)
                : thread([handle, flag = returned]() {
                      handle->Wait();
                      flag->store(true, std::memory_order_release);
                  }) {}

            ~AsyncWaiter() {
                if (!thread.joinable()) {
                    return;
                }
                if (returned->load(std::memory_order_acquire)) {
                    thread.join();
                } else {
                    thread.detach();  // the test has already failed; do not hang the run on top of it
                }
            }

            AsyncWaiter(const AsyncWaiter&) = delete;
            AsyncWaiter& operator=(const AsyncWaiter&) = delete;

            [[nodiscard]] bool HasReturned() const {
                return returned->load(std::memory_order_acquire);
            }

            SharedPtr<std::atomic<bool>> returned = MakeShared<std::atomic<bool>>(false);
            std::thread thread;
        };

        constexpr auto kLetWaiterBlock = std::chrono::milliseconds(30);

        /// Runs a blocking Pop of its own queue on its own thread, which owns the state as AsyncWaiter does
        struct AsyncPop {
            struct State {
                TaskQueue queue;
                TaskQueue::TaskFunc task;
                bool got = false;  // read only after `returned`
                std::atomic<bool> returned{false};
            };

            AsyncPop()
                : thread([popped = state]() {
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
                      popped->got = popped->queue.Pop(popped->task);
#pragma GCC diagnostic pop
                      popped->returned.store(true, std::memory_order_release);
                  }) {
            }

            ~AsyncPop() {
                if (state->returned.load(std::memory_order_acquire)) {
                    thread.join();
                } else {
                    thread.detach();  // the test has already failed; do not hang the run on top of it
                }
            }

            AsyncPop(const AsyncPop&) = delete;
            AsyncPop& operator=(const AsyncPop&) = delete;

            [[nodiscard]] bool HasReturned() const {
                return state->returned.load(std::memory_order_acquire);
            }

            SharedPtr<State> state = MakeShared<State>();
            std::thread thread;
        };

        /// Lifts the mark of LiveTasks::MarkPoolStopping when the case ends. Declare it before the pool, so that it goes after the join
        struct PoolStoppingReset {
            PoolStoppingReset() = default;
            ~PoolStoppingReset() {
                Detail::LiveTasks::GetInstance().ClearPoolStopping();
            }

            PoolStoppingReset(const PoolStoppingReset&) = delete;
            PoolStoppingReset& operator=(const PoolStoppingReset&) = delete;
        };

        /// State shared between a test and a coroutine; the test owns it and outlives every task that uses it.
        struct LifetimeProbe {
            std::atomic<bool> gate{false};
            std::atomic<bool> parked{false};
            std::atomic<bool> finished{false};
            std::atomic<bool> frameDestroyed{false};
            std::atomic<bool> destroyedBeforeFinish{false};
        };

        /// Passed to a coroutine by value, so it lives in the coroutine frame and is destroyed with it.
        /// Records whether the frame went away before the task body completed.
        class FrameGuard {
        public:
            explicit FrameGuard(LifetimeProbe& probe) : _probe(&probe) {}
            FrameGuard(FrameGuard&& other) noexcept : _probe(std::exchange(other._probe, nullptr)) {}

            FrameGuard(const FrameGuard&) = delete;
            FrameGuard& operator=(const FrameGuard&) = delete;
            FrameGuard& operator=(FrameGuard&&) = delete;

            ~FrameGuard() {
                if (_probe != nullptr) {
                    _probe->destroyedBeforeFinish.store(!_probe->finished.load(std::memory_order_acquire), std::memory_order_release);
                    _probe->frameDestroyed.store(true, std::memory_order_release);
                }
            }

        private:
            LifetimeProbe* _probe;
        };

        /// Waits for probe.gate on whatever thread runs it, optionally after hopping to the pool first.
        Task<void> ProbeTask([[maybe_unused]] FrameGuard guard, LifetimeProbe& probe, bool hopToBackground) {
            if (hopToBackground) {
                co_await SwitchToBackground();
            }
            while (!probe.gate.load(std::memory_order_acquire)) {
                std::this_thread::yield();
            }
            probe.finished.store(true, std::memory_order_release);
            co_return;
        }

        /// Parks on a delay that never expires within a test run, standing in for a task that Shutdown strands.
        /// The delayed job keeps its coroutine_handle after AbandonAll has freed the frame: it is never due within a run, even in the cases
        /// that pump the delayed queue, and the shutdown of the engine environment drops it unrun.
        Task<void> ParkedTask([[maybe_unused]] FrameGuard guard, LifetimeProbe& probe) {
            probe.parked.store(true, std::memory_order_release);
            co_await Delay(std::chrono::hours(1));
            probe.finished.store(true, std::memory_order_release);
            co_return;
        }

        /// Starts a ParkedTask on the calling thread: it is parked on return and no worker holds a reference to the handle, as the start job
        /// of TaskManager::Run still may when the task reports that it parked.
        IntrusivePtr<TaskHandle<void>> StartParked(LifetimeProbe& probe) {
            auto handle = New<TaskHandle<void>>(ParkedTask(FrameGuard(probe), probe));
            handle->Start();
            return handle;
        }

    }  // namespace

    /// Tests that go through the real TaskManager (and so need the engine core services).
    class TaskManagerLifetimeTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }
    };

    TEST(TaskSystemTest, TaskBasic) {
        {
            auto task = SimpleVoidTask();
            EXPECT_TRUE(task.IsValid());
            EXPECT_FALSE(task.IsDone()) << "Task should not be done before execution";

            auto result = task.GetResult();  // Run to completion
            EXPECT_TRUE(result.has_value()) << "Task should complete successfully";
            EXPECT_TRUE(task.IsDone()) << "Task should be done after GetResult";
        }

        {
            auto task1 = SimpleVoidTask();
            auto task2 = std::move(task1);

            EXPECT_FALSE(task1.IsValid()) << "Moved-from task should be invalid";
            EXPECT_TRUE(task2.IsValid()) << "Moved-to task should be valid";
        }
    }

    TEST(TaskSystemTest, TaskWithValue) {
        {
            auto task = SimpleIntTask(21);
            auto result = task.GetResult();
            ASSERT_TRUE(result.has_value()) << "Task should return a value";
            EXPECT_EQ(*result, 42);
        }

        // Nested tasks: (10*2) + (20*2) = 60
        {
            auto task = NestedTask();
            auto result = task.GetResult();
            ASSERT_TRUE(result.has_value()) << "Nested task should return a value";
            EXPECT_EQ(*result, 60);
        }
    }

    TEST(TaskSystemTest, TaskQueue) {
        TaskQueue queue;

        {
            std::atomic<int> counter{0};

            queue.Push([&counter]() { counter++; });
            queue.Push([&counter]() { counter++; });

            EXPECT_EQ(queue.Size(), 2u);

            TaskQueue::TaskFunc task;
            ASSERT_TRUE(queue.TryPop(task)) << "TryPop should succeed";
            task();
            EXPECT_EQ(counter.load(), 1);

            ASSERT_TRUE(queue.TryPop(task)) << "Second TryPop should succeed";
            task();
            EXPECT_EQ(counter.load(), 2);

            EXPECT_FALSE(queue.TryPop(task)) << "TryPop on empty queue should fail";
        }

        {
            queue.Push([]() {});
            queue.Push([]() {});

            TaskQueue::TaskFunc task;
            EXPECT_TRUE(queue.TrySteal(task)) << "TrySteal should succeed";
            EXPECT_EQ(queue.Size(), 1u) << "Queue should have 1 task after steal";
        }

        {
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
            queue.Stop();
            EXPECT_TRUE(queue.IsStopped());
#pragma GCC diagnostic pop
        }
    }

    TEST(TaskSystemTest, TaskQueuePushWakesAWaitingPop) {
#if BE_SINGLE_THREAD
        GTEST_SKIP() << "needs worker threads (BE_SINGLE_THREAD)";
#endif
        std::atomic<bool> ran{false};
        AsyncPop pop;
        std::this_thread::sleep_for(kLetWaiterBlock);

        pop.state->queue.Push([&ran]() { ran.store(true, std::memory_order_release); });

        ASSERT_TRUE(WaitUntil([&pop]() { return pop.HasReturned(); })) << "Push() did not wake the waiting Pop()";
        ASSERT_TRUE(pop.state->got);
        pop.state->task();
        EXPECT_TRUE(ran.load(std::memory_order_acquire));
    }

    TEST(TaskSystemTest, TaskQueueStopReleasesAWaitingPop) {
#if BE_SINGLE_THREAD
        GTEST_SKIP() << "needs worker threads (BE_SINGLE_THREAD)";
#endif
        AsyncPop pop;
        std::this_thread::sleep_for(kLetWaiterBlock);

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
        pop.state->queue.Stop();
#pragma GCC diagnostic pop

        ASSERT_TRUE(WaitUntil([&pop]() { return pop.HasReturned(); })) << "Stop() did not release the waiting Pop()";
        EXPECT_FALSE(pop.state->got);
    }

    namespace {

        /// What a task owns in the move-only tests: counts its destructions, so a double destroy or a leak shows as a count other than 1.
        /// The task holds it through a UniquePtr, so a moved task leaves no second owner.
        struct CaptureProbe {
            explicit CaptureProbe(std::atomic<int>& destroyed) : _destroyed(&destroyed) {}
            ~CaptureProbe() {
                _destroyed->fetch_add(1, std::memory_order_relaxed);
            }
            CaptureProbe(const CaptureProbe&) = delete;
            CaptureProbe& operator=(const CaptureProbe&) = delete;

        private:
            std::atomic<int>* _destroyed;
        };

        /// A task that owns a CaptureProbe and counts its runs.
        TaskQueue::TaskFunc MakeOwningTask(std::atomic<int>& ran, std::atomic<int>& destroyed) {
            return [probe = MakeUnique<CaptureProbe>(destroyed), &ran]() { ran.fetch_add(1, std::memory_order_relaxed); };
        }

    }  // namespace

    TEST(TaskSystemTest, QueueMovesATaskWithAMoveOnlyCapture) {
        std::atomic<int> ran{0};
        std::atomic<int> destroyed{0};
        {
            TaskQueue queue;
            queue.Push(MakeOwningTask(ran, destroyed));
            queue.Push(MakeOwningTask(ran, destroyed));
            queue.Push(MakeOwningTask(ran, destroyed));

            TaskQueue::TaskFunc task;
            ASSERT_TRUE(queue.TryPop(task));
            task();
            ASSERT_TRUE(queue.TrySteal(task));  // overwrites the finished one: its capture dies here
            EXPECT_EQ(destroyed.load(), 1);
            task();
            EXPECT_EQ(ran.load(), 2);

            queue.Clear();  // the third one never runs
            EXPECT_EQ(destroyed.load(), 2);
        }
        EXPECT_EQ(destroyed.load(), 3) << "the last holder of a stolen task destroys it once";
        EXPECT_EQ(ran.load(), 2);
    }

    TEST(TaskSystemTest, UnrunTasksOfAQueueAreDestroyedOnceWithIt) {
        std::atomic<int> ran{0};
        std::atomic<int> destroyed{0};
        {
            TaskQueue queue;
            queue.Push(MakeOwningTask(ran, destroyed));
            queue.Push(MakeOwningTask(ran, destroyed));
        }
        EXPECT_EQ(destroyed.load(), 2);
        EXPECT_EQ(ran.load(), 0);
    }

    TEST(TaskSystemTest, PoolRunsATaskWithAMoveOnlyCaptureAndDestroysItOnce) {
#if BE_SINGLE_THREAD
        GTEST_SKIP() << "needs worker threads (BE_SINGLE_THREAD)";
#endif
        std::atomic<int> ran{0};
        std::atomic<int> destroyed{0};
        {
            ThreadPool pool(2);
            pool.Submit(MakeOwningTask(ran, destroyed));
            pool.SubmitToThread(1, MakeOwningTask(ran, destroyed));
            EXPECT_TRUE(WaitUntil([&ran]() { return ran.load() == 2; }));
            pool.Shutdown();  // a worker keeps its last task until it takes another one or ends
        }
        EXPECT_EQ(ran.load(), 2);
        EXPECT_EQ(destroyed.load(), 2);
    }

    TEST(TaskSystemTest, InlinePoolRunsATaskWithAMoveOnlyCaptureAndDestroysItOnce) {
        std::atomic<int> ran{0};
        std::atomic<int> destroyed{0};
        {
            ThreadPool pool{ThreadPool::InlineTag{}};
            TaskScheduler scheduler;
            scheduler.Initialize(&pool);
            scheduler.Schedule(MakeOwningTask(ran, destroyed), TaskPriority::Normal, ThreadType::Background);
            EXPECT_EQ(ran.load(), 1) << "an inline job is done when Schedule returns";
            EXPECT_EQ(destroyed.load(), 1) << "the wrapper that nests the task is gone with the job";
            scheduler.Shutdown();
        }
        EXPECT_EQ(destroyed.load(), 1);
    }

    TEST(TaskSystemTest, SchedulerMovesTasksWithAMoveOnlyCaptureOnEveryRoute) {
#if BE_SINGLE_THREAD
        GTEST_SKIP() << "needs worker threads (BE_SINGLE_THREAD)";
#endif
        std::atomic<int> ran{0};
        std::atomic<int> destroyed{0};
        ThreadPool pool(1);
        TaskScheduler scheduler;
        scheduler.Initialize(&pool);

        scheduler.Schedule(MakeOwningTask(ran, destroyed), TaskPriority::Normal, ThreadType::MainThread);
        scheduler.Schedule(MakeOwningTask(ran, destroyed), TaskPriority::High, ThreadType::MainThread);
        scheduler.ScheduleDelayed(MakeOwningTask(ran, destroyed), std::chrono::nanoseconds(0), TaskPriority::Normal, ThreadType::MainThread);
        scheduler.ScheduleDelayed(MakeOwningTask(ran, destroyed), std::chrono::nanoseconds(0), TaskPriority::Normal, ThreadType::MainThread, DelayClock::GameTime);
        EXPECT_EQ(destroyed.load(), 0);

        scheduler.ProcessDelayedTasks();  // releases both delayed tasks into the main-thread queue
        EXPECT_EQ(scheduler.GetMainThreadQueueSize(), 4u);
        scheduler.ProcessMainThreadTasks();
        EXPECT_EQ(ran.load(), 4);
        EXPECT_EQ(destroyed.load(), 4) << "each task is destroyed once, after its run";

        scheduler.Shutdown();
        pool.Shutdown();
        EXPECT_EQ(destroyed.load(), 4);
    }

    TEST(TaskSystemTest, SchedulerShutdownDestroysUnrunTasksOnce) {
#if BE_SINGLE_THREAD
        GTEST_SKIP() << "needs worker threads (BE_SINGLE_THREAD)";
#endif
        std::atomic<int> ran{0};
        std::atomic<int> destroyed{0};
        ThreadPool pool(1);
        TaskScheduler scheduler;
        scheduler.Initialize(&pool);

        scheduler.Schedule(MakeOwningTask(ran, destroyed), TaskPriority::Normal, ThreadType::MainThread);
        scheduler.ScheduleDelayed(MakeOwningTask(ran, destroyed), std::chrono::hours(1), TaskPriority::Normal, ThreadType::MainThread);
        scheduler.ScheduleDelayed(MakeOwningTask(ran, destroyed), std::chrono::hours(1), TaskPriority::Normal, ThreadType::MainThread, DelayClock::GameTime);
        EXPECT_EQ(destroyed.load(), 0);

        scheduler.Shutdown();
        EXPECT_EQ(destroyed.load(), 3);
        EXPECT_EQ(ran.load(), 0);
        pool.Shutdown();
        EXPECT_EQ(destroyed.load(), 3);
    }

    TEST(TaskSystemTest, ThreadPoolExecutesTasks) {
#if BE_SINGLE_THREAD
        GTEST_SKIP() << "needs worker threads (BE_SINGLE_THREAD)";
#endif
        ThreadPool pool(2);
        std::atomic<int> counter{0};

        pool.Submit([&counter]() { counter++; });
        pool.Submit([&counter]() { counter++; });
        pool.Submit([&counter]() { counter++; });

        EXPECT_TRUE(WaitUntil([&counter]() { return counter.load() == 3; })) << "All 3 tasks should be executed, got " << counter.load();

        pool.Shutdown();
        EXPECT_TRUE(pool.IsStopped()) << "Pool should be stopped after Shutdown";
    }

    TEST(TaskSystemTest, ThreadPoolThreadCount) {
#if BE_SINGLE_THREAD
        GTEST_SKIP() << "needs worker threads (BE_SINGLE_THREAD)";
#endif
        ThreadPool pool(4);
        EXPECT_EQ(pool.GetThreadCount(), 4u);
    }

    TEST(TaskSystemTest, CancellationToken) {
        // Basic cancellation
        {
            auto token = CancellationToken::Create();
            EXPECT_TRUE(token.IsValid());
            EXPECT_FALSE(token.IsCancelled()) << "Token should not be cancelled initially";

            token.Cancel();
            EXPECT_TRUE(token.IsCancelled()) << "Token should be cancelled after Cancel()";
        }

        // CheckCancellation (instead of ThrowIfCancelled)
        {
            auto token = CancellationToken::Create();
            token.Cancel();

            auto result = token.CheckCancellation();
            ASSERT_FALSE(result.has_value()) << "CheckCancellation should return an error on a cancelled token";
            EXPECT_TRUE(result.error() == TaskError::Cancelled) << "Error should be Cancelled";
        }
    }

    TEST(TaskSystemTest, TaskGroupOperations) {
        TaskGroup group;
        EXPECT_EQ(group.Size(), 0u) << "New group should be empty";

        auto handle1 = New<TaskHandle<void>>(SimpleVoidTask());
        auto handle2 = New<TaskHandle<void>>(SimpleVoidTask());

        group.Add(handle1);
        group.Add(handle2);

        EXPECT_EQ(group.Size(), 2u);
    }

    TEST(TaskSystemTest, TaskGroupCancelAll) {
        TaskGroup group;
        auto handle = New<TaskHandle<void>>(SimpleVoidTask());
        group.Add(handle);

        group.CancelAll();
        EXPECT_TRUE(handle->IsCancelled()) << "Handle should be cancelled after CancelAll";
    }

    TEST(TaskSystemTest, WaitBlocksUntilTaskFinishes) {
#if BE_SINGLE_THREAD
        GTEST_SKIP() << "needs worker threads (BE_SINGLE_THREAD)";
#endif
        std::atomic<bool> gate{false};
        std::atomic<bool> finished{false};
        IntrusivePtr<TaskHandle<void>> handle;
        ThreadPool pool(1);
        handle = StartOnPool(pool, GatedTask(gate, finished));

        AsyncWaiter waiter(handle);
        std::this_thread::sleep_for(kLetWaiterBlock);
        EXPECT_FALSE(waiter.HasReturned()) << "Wait() returned while the task was still running";

        gate.store(true, std::memory_order_release);
        EXPECT_TRUE(WaitUntil([&waiter]() { return waiter.HasReturned(); })) << "Wait() did not return after the task finished";
        EXPECT_TRUE(finished.load(std::memory_order_acquire)) << "Wait() returned before the task body completed";
        EXPECT_TRUE(handle->IsDone());
        EXPECT_TRUE(handle->GetStatus() == TaskStatus::Completed);
    }

    TEST(TaskSystemTest, WaitWakesAllWaiters) {
#if BE_SINGLE_THREAD
        GTEST_SKIP() << "needs worker threads (BE_SINGLE_THREAD)";
#endif
        std::atomic<bool> gate{false};
        std::atomic<bool> finished{false};
        IntrusivePtr<TaskHandle<void>> handle;
        ThreadPool pool(1);
        handle = StartOnPool(pool, GatedTask(gate, finished));

        AsyncWaiter first(handle);
        AsyncWaiter second(handle);
        AsyncWaiter third(handle);
        std::this_thread::sleep_for(kLetWaiterBlock);
        EXPECT_FALSE(first.HasReturned() || second.HasReturned() || third.HasReturned());

        gate.store(true, std::memory_order_release);
        EXPECT_TRUE(WaitUntil([&]() { return first.HasReturned() && second.HasReturned() && third.HasReturned(); })) << "Not every waiter was woken when the task finished";
    }

    TEST(TaskSystemTest, WaitAfterCompletionReturnsImmediately) {
        // The task finishes inline in Start(), so the signal is already set when Wait() is called.
        auto handle = New<TaskHandle<int>>(SimpleIntTask(21));
        handle->Start();
        EXPECT_TRUE(handle->IsDone());

        handle->Wait();

        auto result = handle->GetResult();
        ASSERT_TRUE(result.has_value());
        EXPECT_EQ(*result, 42);
        EXPECT_TRUE(handle->GetStatus() == TaskStatus::Completed);
    }

    TEST(TaskSystemTest, WaitOnEmptyHandleReturns) {
        auto handle = New<TaskHandle<void>>(Task<void>{});
        EXPECT_TRUE(handle->IsDone());

        AsyncWaiter waiter(handle);
        EXPECT_TRUE(WaitUntil([&waiter]() { return waiter.HasReturned(); })) << "Wait() on a handle without a task never returned";
    }

    TEST(TaskSystemTest, WaitReturnsForTaskCancelledBeforeStart) {
        std::atomic<bool> ran{false};
        auto handle = New<TaskHandle<void>>(FlagTask(ran));

        handle->Cancel();
        handle->Start();  // a cancelled handle is no longer Pending, so the body must not run
        EXPECT_FALSE(ran.load(std::memory_order_acquire)) << "A task cancelled before Start() must not run";

        AsyncWaiter waiter(handle);
        EXPECT_TRUE(WaitUntil([&waiter]() { return waiter.HasReturned(); })) << "Wait() on a cancelled, never-started task blocks forever";

        auto result = handle->GetResult();
        ASSERT_FALSE(result.has_value());
        EXPECT_TRUE(result.error() == TaskError::Cancelled);
    }

    TEST(TaskSystemTest, CancelFromAnotherThreadWakesWait) {
        std::atomic<bool> ran{false};
        auto handle = New<TaskHandle<void>>(FlagTask(ran));  // never started, so only Cancel() can end the wait

        AsyncWaiter waiter(handle);
        std::this_thread::sleep_for(kLetWaiterBlock);
        EXPECT_FALSE(waiter.HasReturned()) << "Wait() returned for a task that is neither finished nor cancelled";

        handle->Cancel();
        EXPECT_TRUE(WaitUntil([&waiter]() { return waiter.HasReturned(); })) << "Cancel() did not wake the blocked Wait()";
    }

    TEST(TaskSystemTest, StatusIsCompletedWithoutCallingWait) {
        auto handle = New<TaskHandle<int>>(SimpleIntTask(21));
        EXPECT_TRUE(handle->GetStatus() == TaskStatus::Pending);

        handle->Start();  // finishes inline

        EXPECT_TRUE(handle->IsDone());
        EXPECT_TRUE(handle->GetStatus() == TaskStatus::Completed) << "A finished task reported a stale status";
    }

    TEST(TaskSystemTest, StatusFollowsATaskRunningOnThePool) {
#if BE_SINGLE_THREAD
        GTEST_SKIP() << "needs worker threads (BE_SINGLE_THREAD)";
#endif
        std::atomic<bool> gate{false};
        std::atomic<bool> finished{false};
        IntrusivePtr<TaskHandle<void>> handle;
        ThreadPool pool(1);
        handle = StartOnPool(pool, GatedTask(gate, finished));

        EXPECT_TRUE(WaitUntil([&handle]() { return handle->GetStatus() == TaskStatus::Running; })) << "The task never reported Running";
        EXPECT_FALSE(handle->IsDone());

        gate.store(true, std::memory_order_release);
        EXPECT_TRUE(WaitUntil([&handle]() { return handle->IsDone(); })) << "The task never finished";
        EXPECT_TRUE(handle->GetStatus() == TaskStatus::Completed) << "A finished task reported a stale status";
    }

    TEST(TaskSystemTest, CancelAfterCompletionIsIgnored) {
        auto handle = New<TaskHandle<int>>(SimpleIntTask(21));
        handle->Start();
        ASSERT_TRUE(handle->IsDone());

        handle->Cancel();

        EXPECT_FALSE(handle->IsCancelled()) << "Cancelling a finished task must not mark it cancelled";
        EXPECT_TRUE(handle->GetStatus() == TaskStatus::Completed);
        auto result = handle->GetResult();
        ASSERT_TRUE(result.has_value()) << "The result of a finished task was discarded by a late Cancel()";
        EXPECT_EQ(*result, 42);
    }

    TEST(TaskSystemTest, ConcurrentStartAndCancelKeepStatusConsistent) {
        // Start() and Cancel() race on a Pending handle. Whoever wins, the status and the cancelled flag must agree:
        // a Cancel() that lands between Start()'s check and its store must not be overwritten by Running.
        constexpr int kRounds = 20000;
        int inconsistent = 0;

        IntrusivePtr<TaskHandle<void>> handle;

        // One canceller for every round, since a thread per round costs far more than the race. Both sides call meet() with the same
        // numbers, and the call returns when the other side has made it too
        std::atomic<int> arrivals{0};
        const auto meet = [&arrivals](int meeting) {
            arrivals.fetch_add(1);
            while (arrivals.load() < 2 * meeting) {
                std::this_thread::yield();
            }
        };
        std::thread canceller([&] {
            for (int round = 0; round < kRounds; ++round) {
                meet(2 * round + 1);
                handle->Cancel();
                meet(2 * round + 2);
            }
        });

        for (int round = 0; round < kRounds; ++round) {
            handle = New<TaskHandle<void>>(SimpleVoidTask());
            meet(2 * round + 1);
            handle->Start();
            meet(2 * round + 2);

            if (handle->IsCancelled() != (handle->GetStatus() == TaskStatus::Cancelled)) {
                ++inconsistent;
            }
        }
        canceller.join();

        EXPECT_EQ(inconsistent, 0) << "Start() overwrote a concurrent Cancel(): cancelled flag and status disagree";
    }

    TEST(TaskSystemTest, LinkedTokenSeesParentCancellation) {
        auto parent = CancellationToken::Create();
        auto child = parent.CreateLinked();
        auto grandchild = child.CreateLinked();

        EXPECT_TRUE(child.IsValid());
        EXPECT_FALSE(child.IsCancelled());
        EXPECT_FALSE(grandchild.IsCancelled());

        parent.Cancel();

        EXPECT_TRUE(child.IsCancelled()) << "Cancelling the parent must cancel the child";
        EXPECT_TRUE(grandchild.IsCancelled()) << "Cancellation must propagate through more than one level";

        auto result = grandchild.CheckCancellation();
        ASSERT_FALSE(result.has_value());
        EXPECT_TRUE(result.error() == TaskError::Cancelled);
    }

    TEST(TaskSystemTest, LinkedTokenCancelDoesNotAffectParent) {
        auto parent = CancellationToken::Create();
        auto child = parent.CreateLinked();
        auto sibling = parent.CreateLinked();

        child.Cancel();

        EXPECT_TRUE(child.IsCancelled());
        EXPECT_FALSE(parent.IsCancelled()) << "Cancelling a child must not cancel its parent";
        EXPECT_FALSE(sibling.IsCancelled()) << "Cancelling a child must not cancel its sibling";
    }

    TEST(TaskSystemTest, LinkedTokenOutlivesParent) {
        CancellationToken child;
        {
            auto parent = CancellationToken::Create();
            child = parent.CreateLinked();
            parent.Cancel();
        }

        EXPECT_TRUE(child.IsCancelled()) << "The child must keep seeing the cancellation after the parent token is gone";
    }

    TEST(TaskSystemTest, ParentTokenOutlivesDroppedChildren) {
        auto parent = CancellationToken::Create();
        {
            auto child = parent.CreateLinked();
            auto grandchild = child.CreateLinked();
            grandchild.Cancel();
        }

        EXPECT_FALSE(parent.IsCancelled()) << "Dropping a child must leave the parent as it was";
        parent.Cancel();
        EXPECT_TRUE(parent.IsCancelled());
    }

    TEST(TaskSystemTest, TokenDroppedOnAnotherThreadWhileACopyIsHeld) {
        constexpr int kRounds = 200;
        for (int round = 0; round < kRounds; ++round) {
            auto parent = CancellationToken::Create();
            CancellationToken child = parent.CreateLinked();
            CancellationToken heldByTask = child;  // what a running task keeps

            std::thread dropper([&parent, moved = std::move(child)]() mutable {
                CancellationToken last = std::move(moved);
                parent.Cancel();
            });
            std::thread holder([task = std::move(heldByTask)]() mutable {
                while (!task.IsCancelled()) {
                    std::this_thread::yield();
                }
                task = CancellationToken();  // the last reference to the state may be this one
            });
            dropper.join();
            holder.join();
            EXPECT_TRUE(parent.IsCancelled());
        }
    }

    TEST(TaskSystemTest, LinkedTokenFromInvalidParentIsIndependent) {
        CancellationToken empty;
        EXPECT_FALSE(empty.IsValid());

        auto child = empty.CreateLinked();
        EXPECT_TRUE(child.IsValid());
        EXPECT_FALSE(child.IsCancelled());

        child.Cancel();
        EXPECT_TRUE(child.IsCancelled());
    }

    TEST(TaskSystemTest, TaskGroupCancelAllCancelsLinkedTokens) {
        TaskGroup group;
        auto linked = group.GetToken().CreateLinked();
        EXPECT_FALSE(linked.IsCancelled());

        group.CancelAll();

        EXPECT_TRUE(linked.IsCancelled()) << "A token linked to the group token must be cancelled by CancelAll()";
    }

    TEST_F(TaskManagerLifetimeTest, DroppedHandleKeepsTaskAliveUntilItFinishes) {
#if BE_SINGLE_THREAD
        GTEST_SKIP() << "needs worker threads (BE_SINGLE_THREAD)";
#endif
        LifetimeProbe probe;

        CoreManager::GetTaskManager().Run(ProbeTask(FrameGuard(probe), probe, false));  // handle dropped on the spot

        std::this_thread::sleep_for(kLetWaiterBlock);  // the body may now be running on a worker, held at the gate
        EXPECT_FALSE(probe.frameDestroyed.load()) << "The coroutine frame was destroyed while the task was still running";

        probe.gate.store(true, std::memory_order_release);
        EXPECT_TRUE(WaitUntil([&probe]() { return probe.finished.load(); })) << "The task never ran to completion";
        EXPECT_TRUE(WaitUntil([&probe]() { return probe.frameDestroyed.load(); })) << "The frame leaked after the task finished";
        EXPECT_FALSE(probe.destroyedBeforeFinish.load()) << "The frame was destroyed before the task body completed";
    }

    TEST_F(TaskManagerLifetimeTest, DroppedHandleKeepsTaskAliveAcrossThreadHop) {
#if BE_SINGLE_THREAD
        GTEST_SKIP() << "needs worker threads (BE_SINGLE_THREAD)";
#endif
        LifetimeProbe probe;

        // Parks on SwitchToBackground first: the awaiter only keeps a coroutine_handle, nothing else owns the frame.
        CoreManager::GetTaskManager().Run(ProbeTask(FrameGuard(probe), probe, true));

        std::this_thread::sleep_for(kLetWaiterBlock);
        EXPECT_FALSE(probe.frameDestroyed.load()) << "The coroutine frame was destroyed while the task was suspended or running";

        probe.gate.store(true, std::memory_order_release);
        EXPECT_TRUE(WaitUntil([&probe]() { return probe.finished.load(); })) << "The task never ran to completion";
        EXPECT_TRUE(WaitUntil([&probe]() { return probe.frameDestroyed.load(); })) << "The frame leaked after the task finished";
        EXPECT_FALSE(probe.destroyedBeforeFinish.load());
    }

    TEST_F(TaskManagerLifetimeTest, KeptHandleOwnsTaskAfterItFinishes) {
#if BE_SINGLE_THREAD
        GTEST_SKIP() << "needs worker threads (BE_SINGLE_THREAD)";
#endif
        LifetimeProbe probe;

        auto handle = CoreManager::GetTaskManager().Run(ProbeTask(FrameGuard(probe), probe, false));
        probe.gate.store(true, std::memory_order_release);
        handle->Wait();

        EXPECT_TRUE(probe.finished.load());
        EXPECT_FALSE(probe.frameDestroyed.load()) << "The frame must live as long as the caller holds the handle";

        handle.Reset();
        EXPECT_TRUE(WaitUntil([&probe]() { return probe.frameDestroyed.load(); })) << "The frame was not released after the last reference went away";
        EXPECT_FALSE(probe.destroyedBeforeFinish.load());
    }

    TEST_F(TaskManagerLifetimeTest, TaskCancelledBeforeStartIsReleasedWithItsHandle) {
        LifetimeProbe probe;
        auto handle = New<TaskHandle<void>>(ProbeTask(FrameGuard(probe), probe, false));

        handle->Cancel();
        handle->Start();  // a cancelled handle is no longer Pending, so it must not keep itself alive
        handle.Reset();

        EXPECT_TRUE(probe.frameDestroyed.load()) << "A task that never started must not outlive its last handle";
        EXPECT_TRUE(probe.destroyedBeforeFinish.load());
    }

    TEST_F(TaskManagerLifetimeTest, AbandonCancelsParkedTaskAndWakesWaiter) {
        LifetimeProbe probe;
        auto handle = StartParked(probe);
        ASSERT_TRUE(probe.parked.load()) << "The task never reached its delay";

        AsyncWaiter waiter(handle);
        std::this_thread::sleep_for(kLetWaiterBlock);
        ASSERT_FALSE(waiter.HasReturned()) << "Wait() returned for a task that is still parked";

        Detail::LiveTasks::GetInstance().AbandonAll();

        ASSERT_TRUE(WaitUntil([&waiter]() { return waiter.HasReturned(); })) << "Wait() on an abandoned task never returned";
        EXPECT_TRUE(handle->IsCancelled());
        EXPECT_TRUE(handle->GetStatus() == TaskStatus::Cancelled);
        auto result = handle->GetResult();
        ASSERT_FALSE(result.has_value());
        EXPECT_TRUE(result.error() == TaskError::Cancelled);
        EXPECT_FALSE(probe.finished.load());
    }

    TEST_F(TaskManagerLifetimeTest, AbandonFreesParkedTaskWhoseHandleWasDropped) {
        LifetimeProbe probe;
        StartParked(probe);  // fire and forget
        ASSERT_TRUE(probe.parked.load()) << "The task never reached its delay";
        EXPECT_FALSE(probe.frameDestroyed.load()) << "The frame must live while the task is parked";

        Detail::LiveTasks::GetInstance().AbandonAll();

        EXPECT_TRUE(probe.frameDestroyed.load()) << "The self-reference of a stranded task leaked its frame";
        EXPECT_TRUE(probe.destroyedBeforeFinish.load());
    }

    TEST_F(TaskManagerLifetimeTest, AbandonKeepsFrameWhileCallerHoldsTheHandle) {
        LifetimeProbe probe;
        auto handle = StartParked(probe);
        ASSERT_TRUE(probe.parked.load()) << "The task never reached its delay";

        Detail::LiveTasks::GetInstance().AbandonAll();
        EXPECT_FALSE(probe.frameDestroyed.load()) << "The frame is owned by the caller's handle and must outlive Abandon";

        handle.Reset();
        EXPECT_TRUE(probe.frameDestroyed.load()) << "The frame was not released with the last handle";
    }

    TEST_F(TaskManagerLifetimeTest, AbandonCancelsTaskThatWasNeverStarted) {
        std::atomic<bool> ran{false};
        auto handle = New<TaskHandle<void>>(FlagTask(ran));  // Pending: its Start() job was lost with a queue
        AsyncWaiter waiter(handle);
        std::this_thread::sleep_for(kLetWaiterBlock);
        ASSERT_FALSE(waiter.HasReturned());

        Detail::LiveTasks::GetInstance().AbandonAll();

        ASSERT_TRUE(WaitUntil([&waiter]() { return waiter.HasReturned(); })) << "Wait() on a task that can never start never returned";
        EXPECT_TRUE(handle->GetStatus() == TaskStatus::Cancelled);

        handle->Start();  // a late Start() must not revive it
        EXPECT_FALSE(ran.load());
    }

    TEST_F(TaskManagerLifetimeTest, AbandonLeavesFinishedTaskAlone) {
        auto handle = CoreManager::GetTaskManager().Run(SimpleIntTask(21));
        handle->Wait();

        Detail::LiveTasks::GetInstance().AbandonAll();

        EXPECT_TRUE(handle->GetStatus() == TaskStatus::Completed);
        EXPECT_FALSE(handle->IsCancelled());
        auto result = handle->GetResult();
        ASSERT_TRUE(result.has_value()) << "A finished task lost its result to Abandon";
        EXPECT_EQ(*result, 42);
    }

    TEST_F(TaskManagerLifetimeTest, AbandonAllFindsTheRestAfterHandlesLeaveInAnyOrder) {
        // Registration order is a, b, c, d, e; the registry is a list through the handles, so leaving as the head, the tail and the middle
        // must each re-link the neighbours.
        auto make = [] { return New<TaskHandle<void>>(SimpleVoidTask()); };  // never started: stays Pending
        auto a = make();
        auto b = make();
        auto c = make();
        auto d = make();
        auto e = make();

        c.Reset();
        e.Reset();
        a.Reset();
        Detail::LiveTasks::GetInstance().AbandonAll();
        EXPECT_EQ(b->GetStatus(), TaskStatus::Cancelled);
        EXPECT_EQ(d->GetStatus(), TaskStatus::Cancelled);

        d.Reset();
        b.Reset();  // the registry is empty now and still works
        auto lone = make();
        Detail::LiveTasks::GetInstance().AbandonAll();
        EXPECT_EQ(lone->GetStatus(), TaskStatus::Cancelled);
    }

    TEST_F(TaskManagerLifetimeTest, HandlesComingAndGoingWhileAbandonAllRuns) {
        // Registration and AbandonAll share one lock: a handle that is being destroyed must never be seen half gone.
        constexpr int kThreads = 4;
        constexpr int kHandlesPerThread = 5000;
        std::atomic<int> running{kThreads};
        // Lives through every AbandonAll: each of them reaches it while the other handles come and go
        const auto witness = New<TaskHandle<void>>(SimpleVoidTask());

        Vector<std::thread> threads;
        for (int i = 0; i < kThreads; ++i) {
            threads.emplace_back([&running] {
                for (int n = 0; n < kHandlesPerThread; ++n) {
                    auto handle = New<TaskHandle<void>>(SimpleVoidTask());  // never started: stays Pending
                }
                running.fetch_sub(1);
            });
        }
        do {
            Detail::LiveTasks::GetInstance().AbandonAll();
        } while (running.load() > 0);
        for (auto& thread : threads) {
            thread.join();
        }
        EXPECT_EQ(witness->GetStatus(), TaskStatus::Cancelled);
    }

    TEST(TaskSystemTest, AnIdleWorkerTakesAJobQueuedBehindABusyWorker) {
#if BE_SINGLE_THREAD
        GTEST_SKIP() << "needs worker threads (BE_SINGLE_THREAD)";
#endif
        constexpr auto kSettle = std::chrono::milliseconds(50);  // both workers reach their idle wait; load only makes the check weaker
        // Declared before the pool: its workers read them until the pool is gone
        std::atomic<bool> release{false};
        std::atomic<bool> started{false};
        std::atomic<bool> followUpRan{false};
        ThreadPool pool(2);
        std::this_thread::sleep_for(kSettle);

        pool.SubmitToThread(0, [&] {
            started.store(true, std::memory_order_release);
            while (!release.load(std::memory_order_acquire)) {
                std::this_thread::yield();
            }
        });
        const bool longJobStarted = WaitUntil([&] { return started.load(std::memory_order_acquire); });
        std::this_thread::sleep_for(kSettle);

        pool.SubmitToThread(0, [&] { followUpRan.store(true, std::memory_order_release); });

        const bool ranBesideTheLongJob = WaitUntil([&] { return followUpRan.load(std::memory_order_acquire); });
        release.store(true, std::memory_order_release);
        EXPECT_TRUE(longJobStarted);
        EXPECT_TRUE(ranBesideTheLongJob) << "the job waited for the long one although the other worker was idle";
    }

    TEST(TaskSystemTest, ShutdownWakesEveryIdleWorker) {
#if BE_SINGLE_THREAD
        GTEST_SKIP() << "needs worker threads (BE_SINGLE_THREAD)";
#endif
        ThreadPool pool(4);
        std::this_thread::sleep_for(std::chrono::milliseconds(50));

        pool.Shutdown();

        EXPECT_TRUE(pool.IsStopped());
    }

    namespace {

        Task<String> LongTextTask() {
            co_return String(128, 'x');
        }

        Task<UniquePtr<int>> MoveOnlyTask() {
            co_return MakeUnique<int>(7);
        }

    }  // namespace

    TEST(TaskSystemTest, ACopyableResultCanBeReadAgain) {
        auto handle = New<TaskHandle<String>>(LongTextTask());
        handle->Start();

        const auto first = handle->GetResult();
        const auto second = handle->GetResult();

        ASSERT_TRUE(first.has_value());
        ASSERT_TRUE(second.has_value());
        EXPECT_EQ(first->size(), 128u);
        EXPECT_EQ(*first, *second);
    }

    TEST(TaskSystemTest, AMoveOnlyResultIsHandedOut) {
        auto handle = New<TaskHandle<UniquePtr<int>>>(MoveOnlyTask());
        handle->Start();

        auto result = handle->GetResult();

        ASSERT_TRUE(result.has_value());
        ASSERT_TRUE(*result);
        EXPECT_EQ(**result, 7);
    }

    TEST(TaskSystemTest, AFinishedTaskIsNotInterrupted) {
        Detail::CompletionEvent event;
        event.Signal();
        bool interrupted = false;

        EXPECT_FALSE(event.InterruptUnlessSignaled([&] { interrupted = true; }));
        EXPECT_FALSE(interrupted);
    }

    TEST(TaskSystemTest, AnInterruptNeverRunsAfterTheTaskFinished) {
        constexpr int kRounds = 500;
        for (int round = 0; round < kRounds; ++round) {
            Detail::CompletionEvent event;
            std::atomic<bool> go{false};
            std::thread finisher([&] {
                while (!go.load(std::memory_order_acquire)) {
                    std::this_thread::yield();
                }
                event.Signal();
            });
            go.store(true, std::memory_order_release);
            bool finishedInside = false;
            event.InterruptUnlessSignaled([&] { finishedInside = event.IsSignaled(); });
            finisher.join();
            ASSERT_FALSE(finishedInside) << "round " << round;
        }
    }

    TEST(TaskSystemTest, ACancelAfterTheTaskFinishedKeepsItsResult) {
        auto handle = New<TaskHandle<int>>(SimpleIntTask(21));
        handle->Start();

        handle->Cancel();

        EXPECT_FALSE(handle->IsCancelled());
        EXPECT_TRUE(handle->GetStatus() == TaskStatus::Completed);
        const auto result = handle->GetResult();
        ASSERT_TRUE(result.has_value());
        EXPECT_EQ(*result, 42);
    }

    TEST(TaskSystemTest, AWaitForAnUnfinishedTaskInAPoolJobAsserts) {
#if BE_SINGLE_THREAD
        GTEST_SKIP() << "needs worker threads (BE_SINGLE_THREAD)";
#elif !ENGINE_ENABLE_ASSERTS
        GTEST_SKIP() << "asserts are compiled out";
#endif
        std::atomic<int> asserts{0};
        const AssertBridge::Capture capture([&asserts](const AssertEvent&) { asserts.fetch_add(1); });
        std::atomic<bool> ran{false};
        std::atomic<bool> returned{false};
        const auto never = New<TaskHandle<void>>(FlagTask(ran));  // never started
        ThreadPool pool(1);
        pool.Submit([&] {
            never->Wait();
            returned.store(true);
        });

        EXPECT_TRUE(WaitUntil([&] { return asserts.load() > 0; })) << "a wait that holds a worker passed silently";
        never->Cancel();  // ends the wait, whatever the assert did
        EXPECT_TRUE(WaitUntil([&] { return returned.load(); }));
    }

    TEST(TaskSystemTest, AStoppingPoolReleasesTheJobsThatWait) {
#if BE_SINGLE_THREAD
        GTEST_SKIP() << "needs worker threads (BE_SINGLE_THREAD)";
#endif
        const AssertBridge::Capture capture;  // a wait in a job asserts; the release is under test here
        const PoolStoppingReset reset;
        std::atomic<bool> ran{false};
        std::atomic<int> waiting{0};
        std::atomic<int> returned{0};
        // Never started, like the task of a Run() that a stopped scheduler drops
        const auto blockedBefore = New<TaskHandle<void>>(FlagTask(ran));
        const auto blockedAfter = New<TaskHandle<void>>(FlagTask(ran));
        ThreadPool pool(2);
        const auto waitFor = [&](const IntrusivePtr<TaskHandle<void>>& handle) {
            pool.Submit([&, handle] {
                waiting.fetch_add(1);
                handle->Wait();
                returned.fetch_add(1);
            });
        };

        waitFor(blockedBefore);
        EXPECT_TRUE(WaitUntil([&] { return waiting.load() == 1; }));
        std::this_thread::sleep_for(kLetWaiterBlock);
        Detail::LiveTasks::GetInstance().MarkPoolStopping();
        waitFor(blockedAfter);

        const bool released = WaitUntil([&] { return returned.load() == 2; });
        if (!released) {  // the join must not hang on top of the failure
            blockedBefore->Cancel();
            blockedAfter->Cancel();
        }
        pool.Shutdown();

        EXPECT_TRUE(released) << "a job waiting for a task that cannot start would hold the join";
        EXPECT_TRUE(blockedBefore->GetStatus() == TaskStatus::Cancelled);
        EXPECT_TRUE(blockedAfter->GetStatus() == TaskStatus::Cancelled);
        EXPECT_FALSE(ran.load());
    }

    TEST(TaskSystemTest, AWaitForASettledTaskInAPoolJobIsLegal) {
#if BE_SINGLE_THREAD
        GTEST_SKIP() << "needs worker threads (BE_SINGLE_THREAD)";
#endif
        std::atomic<int> asserts{0};
        const AssertBridge::Capture capture([&asserts](const AssertEvent&) { asserts.fetch_add(1); });
        std::atomic<bool> ran{false};
        std::atomic<int> value{0};
        const auto finished = New<TaskHandle<int>>(SimpleIntTask(21));
        finished->Start();
        const auto cancelled = New<TaskHandle<void>>(FlagTask(ran));
        cancelled->Cancel();
        ThreadPool pool(1);

        pool.Submit([&] {
            cancelled->Wait();
            if (const auto result = finished->GetResult()) {
                value.store(*result);
            }
        });
        pool.Shutdown();

        EXPECT_EQ(value.load(), 42);
        EXPECT_EQ(asserts.load(), 0);
    }

    TEST(TaskSystemTest, AQueuedJobNobodyWaitsForRunsThroughTheStop) {
#if BE_SINGLE_THREAD
        GTEST_SKIP() << "needs worker threads (BE_SINGLE_THREAD)";
#endif
        const PoolStoppingReset reset;
        std::atomic<bool> ran{false};
        IntrusivePtr<TaskHandle<void>> handle;
        ThreadPool pool(1);
        pool.Submit([&pool] {
            while (!pool.IsStopped()) {
                std::this_thread::yield();
            }
        });
        handle = StartOnPool(pool, FlagTask(ran));  // still queued behind the job above when the pool stops

        Detail::LiveTasks::GetInstance().MarkPoolStopping();
        pool.Shutdown();

        EXPECT_TRUE(ran.load()) << "the release cancelled a task nobody waits for";
        EXPECT_TRUE(handle->GetStatus() == TaskStatus::Completed);
    }

    TEST(TaskSystemTest, DelaySecTakesAnyNumber) {
        using Duration = std::chrono::steady_clock::duration;

        EXPECT_EQ(DelaySec(std::numeric_limits<double>::quiet_NaN()).delay, Duration::zero());
        EXPECT_EQ(DelaySec(-1.0).delay, Duration::zero());
        EXPECT_EQ(DelaySec(std::numeric_limits<double>::infinity()).delay, Duration::max());
        EXPECT_EQ(DelaySec(1e300).delay, Duration::max());
        EXPECT_EQ(DelaySec(0.5).delay, std::chrono::duration_cast<Duration>(std::chrono::milliseconds(500)));
    }

}  // namespace BECore::Tests
