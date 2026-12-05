#include <BECore/Profiler/Alloc/AllocTracker.h>
#include <Common/AllocCheck.h>
#include <Common/HeldWorkers.h>
#include <Common/Wait.h>
#include <TaskSystem/ThreadPool.h>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <gtest/gtest.h>
#include <thread>

namespace BECore::Tests {

    namespace {

        constexpr size_t kInlinePool = 0;
        /// More than any pool here has workers, so some forks are still untaken when their joins start
        constexpr size_t kForks = 16;
        constexpr int kRounds = 100;
        /// Allocations of the process that no fork made (gtest, the logger), tolerated on top of the zero a steady fork is held to
        constexpr uint64_t kStrayAllocations = 16;
        constexpr int kSteadyRounds = 500;
        /// Gives a Join that does not wait for its worker the time to return too early; a correct one passes however long this is
        constexpr std::chrono::milliseconds kEarlyReturnWindow{20};

#if BE_SINGLE_THREAD
        constexpr size_t kWorkerCounts[] = {kInlinePool};
#else
        constexpr size_t kWorkerCounts[] = {kInlinePool, 1, 2, 4};
#endif

        template <typename TTest>
        void WithPool(size_t workers, TTest&& test) {
            if (workers == kInlinePool) {
                ThreadPool pool(ThreadPool::InlineTag{});
                test(pool);
                return;
            }
            ThreadPool pool(workers);
            test(pool);
        }

        /// A forked work that counts its runs. The fields are plain: only the Join orders them with the reader, which the thread sanitizer checks
        struct CountingJob {
            int runs = 0;
            std::thread::id ranOn;
            ThreadPool::ForkedWork forked{*this};

            void operator()() {
                ++runs;
                ranOn = std::this_thread::get_id();
            }
        };

        void ForkAll(ThreadPool& pool, CountingJob (&jobs)[kForks]) {
            for (CountingJob& job : jobs) {
                pool.Fork(job.forked);
            }
        }

        void JoinInOrder(ThreadPool& pool, CountingJob (&jobs)[kForks]) {
            for (CountingJob& job : jobs) {
                pool.Join(job.forked);
            }
        }

        void JoinInReverse(ThreadPool& pool, CountingJob (&jobs)[kForks]) {
            for (size_t i = kForks; i > 0; --i) {
                pool.Join(jobs[i - 1].forked);
            }
        }

        [[nodiscard]] bool EveryJobRan(const CountingJob (&jobs)[kForks], int times) {
            for (const CountingJob& job : jobs) {
                if (job.runs != times) {
                    return false;
                }
            }
            return true;
        }

        [[nodiscard]] bool EveryJobRanOn(const CountingJob (&jobs)[kForks], std::thread::id thread) {
            for (const CountingJob& job : jobs) {
                if (job.ranOn != thread) {
                    return false;
                }
            }
            return true;
        }

    }  // namespace

    TEST(ForkJoinTest, EveryForkRunsExactlyOnceInEitherJoinOrderAndAgain) {
        for (const size_t workers : kWorkerCounts) {
            WithPool(workers, [&](ThreadPool& pool) {
                CountingJob jobs[kForks];
                bool everyRoundRanOnce = true;
                for (int round = 1; round <= kRounds && everyRoundRanOnce; ++round) {
                    ForkAll(pool, jobs);
                    if (round % 2 == 0) {
                        JoinInOrder(pool, jobs);
                    } else {
                        JoinInReverse(pool, jobs);
                    }
                    everyRoundRanOnce = EveryJobRan(jobs, round);
                }
                EXPECT_TRUE(everyRoundRanOnce) << workers << " workers";
                EXPECT_EQ(pool.GetPendingTaskCount(), 0u) << workers << " workers";
            });
        }
    }

#if !BE_SINGLE_THREAD

    TEST(ForkJoinTest, AFreeWorkerRunsAForkBeforeItsJoin) {
        std::atomic<bool> ran{false};
        std::thread::id ranOn;
        auto work = [&] {
            ranOn = std::this_thread::get_id();
            ran.store(true, std::memory_order_release);
        };
        ThreadPool::ForkedWork forked(work);
        ThreadPool pool(2);

        pool.Fork(forked);
        const bool ranBeforeTheJoin = WaitUntil([&] { return ran.load(std::memory_order_acquire); });
        pool.Join(forked);

        EXPECT_TRUE(ranBeforeTheJoin);
        EXPECT_NE(ranOn, std::this_thread::get_id());
    }

    TEST(ForkJoinTest, JoinRunsTheWorkItselfWhenEveryWorkerIsBusy) {
        CountingJob jobs[kForks];
        ThreadPool pool(2);
        HeldWorkers held(pool);
        ASSERT_TRUE(held.AllHeld());

        ForkAll(pool, jobs);
        JoinInOrder(pool, jobs);

        EXPECT_TRUE(EveryJobRan(jobs, 1));
        EXPECT_TRUE(EveryJobRanOn(jobs, std::this_thread::get_id()));
        EXPECT_EQ(pool.GetPendingTaskCount(), 0u);
    }

    TEST(ForkJoinTest, ForkAndJoinFromAPoolJobFinish) {
        // The pool is the last local, so a failed check still joins the job before the locals it uses go
        CountingJob jobs[kForks];
        std::atomic<bool> done{false};
        ThreadPool pool(1);
        pool.Submit([&] {
            ForkAll(pool, jobs);
            JoinInOrder(pool, jobs);
            done.store(true, std::memory_order_release);
        });

        const bool finished = WaitUntil([&] { return done.load(std::memory_order_acquire); });
        pool.Shutdown();
        EXPECT_TRUE(finished);
        EXPECT_TRUE(EveryJobRan(jobs, 1));
    }

    TEST(ForkJoinTest, JoinWaitsForTheWorkerThatIsInsideTheWork) {
        std::atomic<bool> entered{false};
        std::atomic<bool> joining{false};
        bool finished = false;
        auto work = [&] {
            entered.store(true, std::memory_order_release);
            if (WaitUntil([&] { return joining.load(std::memory_order_acquire); })) {
                std::this_thread::sleep_for(kEarlyReturnWindow);
                finished = true;
            }
        };
        ThreadPool::ForkedWork forked(work);
        ThreadPool pool(1);

        pool.Fork(forked);
        const bool taken = WaitUntil([&] { return entered.load(std::memory_order_acquire); });
        joining.store(true, std::memory_order_release);
        pool.Join(forked);

        EXPECT_TRUE(taken);
        EXPECT_TRUE(finished);
    }

    TEST(ForkJoinTest, ForksOutliveAShutdownOfThePool) {
        CountingJob before[kForks];
        CountingJob after[kForks];
        ThreadPool pool(2);
        {
            HeldWorkers held(pool);
            ASSERT_TRUE(held.AllHeld());
            ForkAll(pool, before);
        }  // releases the workers and stops the pool with forks on offer

        ForkAll(pool, after);
        JoinInOrder(pool, before);
        JoinInOrder(pool, after);

        EXPECT_TRUE(EveryJobRan(before, 1));
        EXPECT_TRUE(EveryJobRan(after, 1));
        EXPECT_TRUE(EveryJobRanOn(after, std::this_thread::get_id()));
    }

    TEST(ForkJoinTest, ForksWhileEveryWorkerIsBusyAllocateNothing) {
        CountingJob jobs[kForks];
        ThreadPool pool(4);
        HeldWorkers held(pool);
        ASSERT_TRUE(held.AllHeld());

        ExpectNoAllocations([&] {
            for (int round = 0; round < kSteadyRounds; ++round) {
                ForkAll(pool, jobs);
                JoinInOrder(pool, jobs);
            }
        });
        EXPECT_TRUE(EveryJobRan(jobs, kSteadyRounds));
    }

    TEST(ForkJoinTest, SteadyForksAllocateNothingOnAnyThread) {
        CountingJob jobs[kForks];
        ThreadPool pool(4);
        const auto round = [&] {
            ForkAll(pool, jobs);
            JoinInOrder(pool, jobs);
        };

        for (int i = 0; i < kSteadyRounds; ++i) {
            round();
        }
        const uint64_t before = AllocTracker::GetTotals().count;
        for (int i = 0; i < kSteadyRounds; ++i) {
            round();
        }
        const uint64_t allocations = AllocTracker::GetTotals().count - before;
        pool.Shutdown();

        if constexpr (AllocTracker::kEnabled) {
            EXPECT_LE(allocations, kStrayAllocations) << "allocations over " << kSteadyRounds << " rounds";
        } else {
            GTEST_SKIP() << kNoAllocTracker;
        }
    }

#endif  // !BE_SINGLE_THREAD

}  // namespace BECore::Tests
