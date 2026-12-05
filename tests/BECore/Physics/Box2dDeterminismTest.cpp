#include <BECore/Physics/BridgedWorld.h>
#include <Common/EngineEnvironment.h>
#include <Common/HeldWorkers.h>
#include <Common/Wait.h>
#include <TaskSystem/TaskManager.h>
#include <TaskSystem/ThreadPool.h>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <determinism.h>
#include <gtest/gtest.h>
#include <thread>

namespace BECore::Tests {

    namespace {

        /// Far past upstream's sleep step: a scene that never sleeps fails instead of stepping for ever
        constexpr int kStepLimit = 2 * EXPECTED_SLEEP_STEP;
        constexpr int kWorkers = 4;
        /// A whole run under a sanitizer on a loaded machine stays far below it
        constexpr std::chrono::minutes kRunLimit{5};

        /// Upstream's falling hinges in a bridged world
        class HingeRun {
        public:
            HingeRun(ThreadPool* pool, int workerCount) : _world(pool, workerCount), _hinges(CreateFallingHinges(_world.Id())) {}
            ~HingeRun() {
                DestroyFallingHinges(&_hinges);
            }
            HingeRun(const HingeRun&) = delete;
            HingeRun& operator=(const HingeRun&) = delete;

            void StepUntilAsleep() {
                bool asleep = false;
                for (int step = 0; step < kStepLimit && !asleep; ++step) {
                    _world.Step();
                    asleep = UpdateFallingHinges(_world.Id(), &_hinges);
                }
            }

            void ExpectUpstreamsResult() const {
                EXPECT_EQ(_hinges.sleepStep, EXPECTED_SLEEP_STEP);
                EXPECT_EQ(_hinges.hash, static_cast<uint32_t>(EXPECTED_HASH));
            }

            [[nodiscard]] uint64_t GetEnqueuedTaskCount() const {
                return _world.GetEnqueuedTaskCount();
            }

        private:
            BridgedWorld _world;
            FallingHingeData _hinges;
        };

    }  // namespace

    TEST(Box2dDeterminismTest, ASerialWorldGivesUpstreamsResult) {
        HingeRun run(nullptr, kWorkers);
        run.StepUntilAsleep();

        run.ExpectUpstreamsResult();
        EXPECT_EQ(run.GetEnqueuedTaskCount(), 0u);
    }

#if !BE_SINGLE_THREAD

    TEST(Box2dDeterminismTest, TheResultDoesNotDependOnThreadsOrWorkers) {
        for (const size_t threads : {size_t{1}, size_t{4}}) {
            for (const int workers : {2, 4, 8}) {
                SCOPED_TRACE(testing::Message() << threads << " threads, " << workers << " workers");
                ThreadPool pool(threads);
                HingeRun run(&pool, workers);
                run.StepUntilAsleep();

                run.ExpectUpstreamsResult();
                EXPECT_GT(run.GetEnqueuedTaskCount(), 0u);
            }
        }
    }

    TEST(Box2dDeterminismTest, TheTaskManagersPoolGivesUpstreamsResult) {
        EngineEnvironment::EnsureCoreServices();
        ThreadPool* const pool = TaskManager::GetInstance().GetThreadPool();
        ASSERT_NE(pool, nullptr);
        HingeRun run(pool, kWorkers);
        run.StepUntilAsleep();

        run.ExpectUpstreamsResult();
        EXPECT_GT(run.GetEnqueuedTaskCount(), 0u);
    }

    TEST(Box2dDeterminismTest, StepsFinishWhileEveryWorkerIsBusy) {
        ThreadPool pool(2);
        HeldWorkers held(pool);
        ASSERT_TRUE(held.AllHeld());
        HingeRun run(&pool, kWorkers);
        run.StepUntilAsleep();

        run.ExpectUpstreamsResult();
        EXPECT_GT(run.GetEnqueuedTaskCount(), 0u);
    }

    TEST(Box2dDeterminismTest, StepsFinishOnTheOnlyWorkerOfThePool) {
        ThreadPool pool(1);
        HingeRun run(&pool, kWorkers);
        std::atomic<bool> done{false};
        pool.Submit([&] {
            run.StepUntilAsleep();
            done.store(true, std::memory_order_release);
        });

        const bool finished = WaitUntil([&] { return done.load(std::memory_order_acquire); }, kRunLimit);
        pool.Shutdown();  // joins the job before the run and the flag it uses go
        EXPECT_TRUE(finished);
        run.ExpectUpstreamsResult();
        EXPECT_GT(run.GetEnqueuedTaskCount(), 0u);
    }

    TEST(Box2dDeterminismTest, TwoWorldsStepAtOnceOnOnePool) {
        ThreadPool pool(2);
        // Made on one thread: Box2D's list of worlds is not for several
        HingeRun first(&pool, kWorkers);
        HingeRun second(&pool, kWorkers);

        std::thread other([&] { second.StepUntilAsleep(); });
        first.StepUntilAsleep();
        other.join();

        first.ExpectUpstreamsResult();
        second.ExpectUpstreamsResult();
    }

#endif  // !BE_SINGLE_THREAD

}  // namespace BECore::Tests
