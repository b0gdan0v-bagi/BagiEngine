#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlService.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Threading/Thread.h>
#include <BECore/Time/FrameWake.h>
#include <Common/EngineEnvironment.h>
#include <Common/HeldWorkers.h>
#include <Common/Wait.h>
#include <TaskSystem/TaskManager.h>
#include <atomic>
#include <chrono>
#include <gtest/gtest.h>
#include <thread>

namespace BECore::Tests {

    namespace {

        using namespace std::chrono_literals;

        /// What the engine's services tell a main loop that waits, and the wakes they send it from other threads
        class FrameWakeSourcesTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                // A task of an earlier case reads as done before its worker has asked for the wake (CompletionEvent::Signal). Once every
                // worker has taken a job of its own, each such wake has been sent and Consume() removes it
                if (ThreadPool* pool = CoreManager::GetTaskManager().GetThreadPool()) {
                    const HeldWorkers held(*pool, true);
                    EXPECT_TRUE(held.AllHeld());
                }
                FrameWake::Consume();
            }

            void TearDown() override {
                FrameWake::SetWaiter(nullptr);
                FrameWake::Consume();
            }

            ControlReplyFn Collect() {
                return [this](String) { ++replies; };
            }

            int replies = 0;
            // Not a local of the case: a worker may still be inside Interrupt() when the case ends, and only SetWaiter(nullptr) waits for it
            ConditionFrameWaiter waiter;
        };

        Task<void> FinishWhen(const std::atomic<bool>* go) {
            while (!go->load()) {
                std::this_thread::yield();
            }
            co_return;
        }

        Task<void> FinishAtOnce() {
            co_return;
        }

        /// A scheduler of the case's own, with one worker: what it queues for the main thread nobody else drains
        struct OwnScheduler {
            OwnScheduler() {
                scheduler.Initialize(&pool);
            }

            ~OwnScheduler() {
                scheduler.Shutdown();
                pool.Shutdown();
            }

            TaskScheduler scheduler;
            ThreadPool pool{1};
        };

    }  // namespace

    TEST_F(FrameWakeSourcesTest, ATaskThatFinishesOnAWorkerEndsAWaitAndReadsAsDone) {
#if BE_SINGLE_THREAD
        GTEST_SKIP() << "no worker thread";
#endif
        FrameWake::SetWaiter(&waiter);
        std::atomic<bool> go{false};
        const auto handle = CoreManager::GetTaskManager().Run(FinishWhen(&go));
        FrameWake::Consume();

        go.store(true);
        const auto start = std::chrono::steady_clock::now();
        FrameWake::Wait(kWaitLimit);
        const auto waited = std::chrono::steady_clock::now() - start;
        const bool doneAtTheWake = handle->IsDone();
        handle->Wait();

        EXPECT_LT(waited, kWaitLimit);
        EXPECT_TRUE(doneAtTheWake);
    }

    TEST_F(FrameWakeSourcesTest, ATaskThatFinishesOnTheMainThreadAsksForNoWake) {
        const auto handle = New<TaskHandle<void>>(FinishAtOnce());

        handle->Start();

        EXPECT_TRUE(handle->IsDone());
        EXPECT_FALSE(FrameWake::IsRequested());
    }

    TEST_F(FrameWakeSourcesTest, AMainThreadJobFromAWorkerWakesAndIsWorkUntilDrained) {
#if BE_SINGLE_THREAD
        GTEST_SKIP() << "no worker thread";
#endif
        std::atomic<bool> ran{false};
        OwnScheduler own;
        EXPECT_FALSE(own.scheduler.HasQueuedWork());

        own.pool.Submit([&] { own.scheduler.Schedule([&ran] { ran.store(true); }, TaskPriority::Normal, ThreadType::MainThread); });
        ASSERT_TRUE(WaitUntil([&] { return FrameWake::IsRequested() && own.scheduler.HasQueuedWork(); }));

        own.scheduler.ProcessMainThreadTasks();
        EXPECT_TRUE(ran.load());
        EXPECT_FALSE(own.scheduler.HasQueuedWork());
    }

    TEST_F(FrameWakeSourcesTest, ADelayedTaskScheduledByAWorkerWakes) {
#if BE_SINGLE_THREAD
        GTEST_SKIP() << "no worker thread";
#endif
        for (const DelayClock clock : {DelayClock::WallClock, DelayClock::GameTime}) {
            OwnScheduler own;
            FrameWake::Consume();

            own.pool.Submit([&own, clock] { own.scheduler.ScheduleDelayed([] {}, 1h, TaskPriority::Normal, ThreadType::MainThread, clock); });

            const bool wall = clock == DelayClock::WallClock;
            ASSERT_TRUE(WaitUntil([&] { return FrameWake::IsRequested() && (wall ? own.scheduler.GetNextDelayedTime().has_value() : own.scheduler.GetNextGameDelay().has_value()); }));
            EXPECT_EQ(own.scheduler.GetNextDelayedTime().has_value(), wall);
            EXPECT_EQ(own.scheduler.GetNextGameDelay().has_value(), !wall);
        }
    }

    TEST_F(FrameWakeSourcesTest, TheNearestDelayedTaskOfEachClockIsTold) {
        OwnScheduler own;
        TaskScheduler& scheduler = own.scheduler;
        EXPECT_FALSE(scheduler.GetNextDelayedTime().has_value());
        EXPECT_FALSE(scheduler.GetNextGameDelay().has_value());

        const TaskScheduler::TimePoint before = TaskScheduler::Clock::now();
        scheduler.ScheduleDelayed([] {}, 2h, TaskPriority::Normal, ThreadType::MainThread);
        scheduler.ScheduleDelayed([] {}, 1h, TaskPriority::Normal, ThreadType::MainThread);
        const TaskScheduler::TimePoint after = TaskScheduler::Clock::now();
        scheduler.ScheduleDelayed([] {}, 2s, TaskPriority::Normal, ThreadType::MainThread, DelayClock::GameTime);
        scheduler.ScheduleDelayed([] {}, 500ms, TaskPriority::Normal, ThreadType::MainThread, DelayClock::GameTime);

        const auto wall = scheduler.GetNextDelayedTime();
        ASSERT_TRUE(wall.has_value());
        EXPECT_GE(*wall, before + 1h);
        EXPECT_LE(*wall, after + 1h);
        EXPECT_EQ(scheduler.GetNextGameDelay(), Optional<TaskScheduler::Duration>(500ms));

        scheduler.AdvanceGameTime(0.25);
        EXPECT_EQ(scheduler.GetNextGameDelay(), Optional<TaskScheduler::Duration>(250ms));
        scheduler.AdvanceGameTime(1.0);
        EXPECT_EQ(scheduler.GetNextGameDelay(), Optional<TaskScheduler::Duration>(TaskScheduler::Duration::zero()));
        scheduler.ProcessDelayedTasks();
        EXPECT_EQ(scheduler.GetNextGameDelay(), Optional<TaskScheduler::Duration>(750ms));
    }

    TEST_F(FrameWakeSourcesTest, WhatAControlClientDoesOnItsThreadWakesAndWaitsForADrain) {
        ControlService service;
        IntrusivePtr<ControlClient> client;
        const auto fromAThread = [](auto&& action) {
            Thread thread("FrameWakeTest", action);
            thread.join();
        };
        const auto expectQueuedUntilDrained = [&service](const char* what) {
            SCOPED_TRACE(what);
            EXPECT_TRUE(FrameWake::IsRequested());
            EXPECT_TRUE(service.HasQueuedRequests());
            service.Drain();
            EXPECT_FALSE(service.HasQueuedRequests());
            FrameWake::Consume();
        };

        fromAThread([&] { client = service.OpenConnectionClient(); });
        expectQueuedUntilDrained("connect");
        fromAThread([&] { service.Post(R"({"id":1,"method":"nothing"})", Collect(), client); });
        expectQueuedUntilDrained("request");
        fromAThread([&] { service.CloseConnectionClient(client); });
        expectQueuedUntilDrained("disconnect");
    }

    TEST_F(FrameWakeSourcesTest, ADeferredCallIsPendingUntilItsAnswerAndWhatItHeldBackStaysQueued) {
        ControlService service;
        service.RegisterHandler("later", [](ControlCall& call) { call.DeferFrames(2, [](ControlCall& done) { done.ReplyEmpty(); }); });
        service.Post(R"({"id":1,"method":"later"})", Collect());
        service.Post(R"({"id":2,"method":"nothing"})", Collect());
        EXPECT_FALSE(service.HasPendingCall());

        service.Drain();
        EXPECT_TRUE(service.HasPendingCall());
        service.EndFrame();
        EXPECT_TRUE(service.HasPendingCall());
        service.EndFrame();

        EXPECT_FALSE(service.HasPendingCall());
        EXPECT_EQ(replies, 1);
        EXPECT_TRUE(service.HasQueuedRequests());  // the request behind the barrier still needs a frame
        service.Drain();
        EXPECT_FALSE(service.HasQueuedRequests());
        EXPECT_EQ(replies, 2);
    }

}  // namespace BECore::Tests
