#include <BECore/Physics/JoltTestWorld.h>
#include <Common/AllocCheck.h>
#include <Common/HeldWorkers.h>
#include <Common/Wait.h>
#include <Physics/Jolt/JoltJobSystem.h>
#include <TaskSystem/ThreadPool.h>
#include <atomic>
#include <cstring>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr float kDropHeight = 4.0f;
        constexpr float kRestHeightTolerance = 0.05f;
        constexpr float kRestDriftTolerance = 0.05f;
        constexpr float kRestSpeed = 0.05f;
        /// Long enough for a sphere to fall from kDropHeight and settle
        constexpr int kSettleSteps = 240;
        constexpr int kStackedBoxes = 20;
        constexpr int kSpheres = 6;
        constexpr int kSceneSteps = 90;
        constexpr int kSteadySteps = 60;
        constexpr float kStackSkew = 0.04f;
        constexpr float kSphereSpacing = 2.5f;
        constexpr float kSphereFirstHeight = kDropHeight + 12.0f;
        constexpr float kLastSphereStartHeight = kSphereFirstHeight + kSphereSpacing * (kSpheres - 1);
        constexpr size_t kWorkers = 2;
        constexpr size_t kMoreWorkers = 4;
        constexpr size_t kThreadWorlds = 3;

        /// @p workers workers, or the inline pool of a single-thread build
        UniquePtr<ThreadPool> MakeTestPool(size_t workers) {
#if BE_SINGLE_THREAD
            return MakeUnique<ThreadPool>(ThreadPool::InlineTag{});
#else
            return MakeUnique<ThreadPool>(workers);
#endif
        }

        /// A skewed stack that falls over and spheres that land on it: any difference in the order of the work shows in the bits of the poses
        void BuildScene(JoltTestWorld& world) {
            world.AddFloor();
            for (int i = 0; i < kStackedBoxes; ++i) {
                world.AddBox(kStackSkew * static_cast<float>(i % 3), JoltTestWorld::kBoxHalfExtent + 2.0f * JoltTestWorld::kBoxHalfExtent * static_cast<float>(i), 0.0f);
            }
            for (int i = 0; i < kSpheres; ++i) {
                world.AddSphere(-1.5f + 0.7f * static_cast<float>(i), kSphereFirstHeight + kSphereSpacing * static_cast<float>(i), 0.1f * static_cast<float>(i));
            }
        }

        Vector<float> StepScene(JoltJobSystem& jobs) {
            JoltTestWorld world(jobs);
            BuildScene(world);
            world.Step(kSceneSteps);
            return world.GetPoses();
        }

        bool SameBits(const Vector<float>& first, const Vector<float>& second) {
            return first.size() == second.size() && std::memcmp(first.data(), second.data(), first.size() * sizeof(float)) == 0;
        }

        void ExpectSphereAtRest(JoltJobSystem& jobs) {
            JoltTestWorld world(jobs);
            world.AddFloor();
            const JPH::BodyID sphere = world.AddSphere(0.0f, kDropHeight, 0.0f);
            world.Step(kSettleSteps);

            EXPECT_NEAR(world.GetPosition(sphere).GetY(), JoltTestWorld::kFloorTop + JoltTestWorld::kSphereRadius, kRestHeightTolerance);
            EXPECT_NEAR(world.GetPosition(sphere).GetX(), 0.0f, kRestDriftTolerance);
            EXPECT_LT(world.GetLinearVelocity(sphere).Length(), kRestSpeed);
        }

    }  // namespace

    TEST(JoltJobSystemTest, ASphereComesToRestOnTheFloorWithWorkers) {
        const UniquePtr<ThreadPool> pool = MakeTestPool(kWorkers);
        JoltJobSystem jobs(pool.get());
        ExpectSphereAtRest(jobs);
    }

    TEST(JoltJobSystemTest, ASphereComesToRestOnTheFloorWithoutAPool) {
        JoltJobSystem jobs(nullptr);
        EXPECT_EQ(jobs.GetMaxConcurrency(), 1);
        ExpectSphereAtRest(jobs);
    }

    TEST(JoltJobSystemTest, ThePosesAreTheSameBitsWithNoPoolAndWithWorkers) {
        JoltJobSystem inlineJobs(nullptr);
        const Vector<float> inlinePoses = StepScene(inlineJobs);
        ASSERT_EQ(inlinePoses.size(), static_cast<size_t>(1 + kStackedBoxes + kSpheres) * JoltTestWorld::kPoseFloats);
        // The scene moved, so equal bits are not equal rest: the last sphere has fallen from its start
        constexpr size_t kHeight = 1;
        EXPECT_LT(inlinePoses[inlinePoses.size() - JoltTestWorld::kPoseFloats + kHeight], kLastSphereStartHeight - 1.0f);

        for (const size_t workers : {kWorkers, kMoreWorkers}) {
            const UniquePtr<ThreadPool> pool = MakeTestPool(workers);
            JoltJobSystem jobs(pool.get());
            // Repeated, since a wrong order of two jobs shows only on some runs
            for (int run = 0; run < 3; ++run) {
                EXPECT_TRUE(SameBits(StepScene(jobs), inlinePoses)) << workers << " workers, run " << run;
            }
        }
    }

    TEST(JoltJobSystemTest, AStepOnAPoolWhoseWorkersAreAllBusyStillFinishes) {
        if (!Thread::kAvailable) {
            GTEST_SKIP() << "a single-thread build has no worker to hold";
        }
        ThreadPool pool(kWorkers);
        HeldWorkers held(pool);
        ASSERT_TRUE(held.AllHeld());
        JoltJobSystem jobs(&pool);
        Vector<float> poses;
        std::atomic<bool> done{false};
        Thread stepper("Jolt step", [&] {
            poses = StepScene(jobs);
            done.store(true, std::memory_order_release);
        });
        const bool finished = WaitUntil([&] { return done.load(std::memory_order_acquire); });
        // Always: a step that did not finish ends once the workers are free, and the job system waits for their tasks
        held.Release();
        stepper.join();

        EXPECT_TRUE(finished) << "the step waited for a worker";
        EXPECT_GT(jobs.GetQueuedJobCount(), 0u);
        JoltJobSystem inlineJobs(nullptr);
        EXPECT_TRUE(SameBits(poses, StepScene(inlineJobs)));
    }

    TEST(JoltJobSystemTest, WorkersTakeTheJobsOfAStepAndAnInlineRunQueuesNone) {
        JoltJobSystem inlineJobs(nullptr);
        StepScene(inlineJobs);
        EXPECT_EQ(inlineJobs.GetQueuedJobCount(), 0u);

        const UniquePtr<ThreadPool> pool = MakeTestPool(kWorkers);
        JoltJobSystem jobs(pool.get());
        EXPECT_EQ(jobs.GetMaxConcurrency(), static_cast<int>(pool->GetThreadCount()) + 1);
        const uint64_t before = jobs.GetQueuedJobCount();
        StepScene(jobs);
        if (pool->GetThreadCount() > 0) {
            EXPECT_GT(jobs.GetQueuedJobCount(), before);
        } else {
            EXPECT_EQ(jobs.GetQueuedJobCount(), 0u);
        }
    }

    TEST(JoltJobSystemTest, WorldsStepOnThreadsOfTheirOwnShareOneJobSystemAndOnePool) {
        if (!Thread::kAvailable) {
            GTEST_SKIP() << "a single-thread build has no thread to step a world on";
        }
        JoltJobSystem inlineJobs(nullptr);
        const Vector<float> alone = StepScene(inlineJobs);

        ThreadPool pool(kWorkers);
        // Every step holds barriers while it waits, so the job system has the barriers of all the steps that overlap
        JoltJobSystem jobs(&pool, JPH::cMaxPhysicsJobs * kThreadWorlds, JPH::cMaxPhysicsBarriers * kThreadWorlds);
        Array<Vector<float>, kThreadWorlds> poses;
        Array<Thread, kThreadWorlds> threads;
        for (size_t i = 0; i < kThreadWorlds; ++i) {
            threads[i] = Thread("Jolt world", [&jobs, &poses, i] { poses[i] = StepScene(jobs); });
        }
        for (Thread& thread : threads) {
            thread.join();
        }
        for (size_t i = 0; i < kThreadWorlds; ++i) {
            EXPECT_TRUE(SameBits(poses[i], alone)) << "world " << i;
        }
    }

    TEST(JoltJobSystemTest, HandingJobsToWorkersAllocatesNothingBeyondWhatJoltDoesInline) {
        if constexpr (!AllocTracker::kEnabled) {
            GTEST_SKIP() << kNoAllocTracker;
        }
        // Counted on every thread: the jobs are made and run on the workers too. Jolt's own allocations per step (its job functions) are
        // the same inline, so what workers add is what the bridge costs
        const auto allocationsOfSteadySteps = [](ThreadPool* pool) {
            JoltJobSystem jobs(pool);
            JoltTestWorld world(jobs);
            world.SetAllowSleeping(false);
            BuildScene(world);
            world.Step(kSettleSteps);
            const uint64_t before = AllocTracker::GetTotals().count;
            world.Step(kSteadySteps);
            return AllocTracker::GetTotals().count - before;
        };
        const uint64_t inlineAllocations = allocationsOfSteadySteps(nullptr);
        const UniquePtr<ThreadPool> pool = MakeTestPool(kWorkers);
        const uint64_t workerAllocations = allocationsOfSteadySteps(pool.get());

        EXPECT_LE(workerAllocations, inlineAllocations + kSteadySteps) << "inline " << inlineAllocations;
    }

    TEST(JoltJobSystemTest, AStepGivesEveryBarrierBack) {
        const UniquePtr<ThreadPool> pool = MakeTestPool(kWorkers);
        constexpr JPH::uint kBarriers = JPH::cMaxPhysicsBarriers;
        {
            JoltJobSystem jobs(pool.get(), JPH::cMaxPhysicsJobs, kBarriers);
            StepScene(jobs);

            // The limit of the constructor: one barrier more is nullptr
            Vector<JPH::JobSystem::Barrier*> barriers;
            for (JPH::uint i = 0; i < kBarriers; ++i) {
                barriers.push_back(jobs.CreateBarrier());
                EXPECT_NE(barriers.back(), nullptr) << "barrier " << i;
            }
            EXPECT_EQ(jobs.CreateBarrier(), nullptr);
            for (JPH::JobSystem::Barrier* barrier : barriers) {
                jobs.DestroyBarrier(barrier);
            }
            // The destructor of the base asserts that none is left, which fails this case through the engine's assert
        }
    }

}  // namespace BECore::Tests
