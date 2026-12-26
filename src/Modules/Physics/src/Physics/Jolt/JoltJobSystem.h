#pragma once

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Core/FixedSizeFreeList.h>
#include <Jolt/Core/JobSystemWithBarrier.h>
#include <Jolt/Physics/PhysicsSettings.h>
// clang-format on
#include <BECore/RefCounted/IntrusivePtr.h>
#include <TaskSystem/ThreadPool.h>
#include <atomic>
#include <cstdint>

namespace BECore {

    /**
     * Jolt's jobs on a ThreadPool. A job that can run is submitted to the pool, and the thread that waits for a barrier runs the jobs of that
     * barrier itself (JobSystemWithBarrier::WaitForJobs), so a step finishes however busy the pool is and may run on a pool job. Without
     * workers (no pool, an inline pool) a job runs inside the call that queues it.
     *
     * Any thread may queue a job (a finishing job queues the jobs that waited for it), and several worlds may step at once on one job
     * system, each step holding up to cMaxPhysicsBarriers barriers. A job system that runs out of barriers hands out nullptr, so
     * @p maxBarriers must cover the steps that overlap.
     *
     * Jolt's header for the sources of this module and its tests only: it includes Jolt.
     */
    class JoltJobSystem final : public JPH::JobSystemWithBarrier {
    public:
        /**
         * @param pool null or without workers: everything runs on the stepping thread; otherwise it must outlive the job system
         * @param maxJobs jobs alive at once, those of overlapping steps together: a done job stays in the run queue until a task of the pool
         * pops it or a wait for a barrier ends. Short of jobs, AllocateJob() reports and spins until one is freed
         */
        explicit JoltJobSystem(ThreadPool* pool, JPH::uint maxJobs = JPH::cMaxPhysicsJobs, JPH::uint maxBarriers = JPH::cMaxPhysicsBarriers);

        /// Waits for the jobs that run in the pool at this moment, not for the ones that wait in it. Destroy it after every world that stepped on it
        ~JoltJobSystem() override;

        /// Workers plus the thread that waits, which runs jobs too; the same for the life of the object
        [[nodiscard]] int GetMaxConcurrency() const override {
            return _maxConcurrency;
        }

        void WaitForJobs(Barrier* barrier) override;

        JobHandle CreateJob(const char* name, JPH::ColorArg color, const JobFunction& function, JPH::uint32 numDependencies) override;
        void CreateJobs(const char* name, JPH::ColorArg color, const JobFunction& function, JobHandle* outJobs, JPH::uint32 numJobs, JPH::uint32 numDependencies) override;

        /// Jobs handed to the pool since the job system was built. Never counts a job that ran inline
        [[nodiscard]] uint64_t GetQueuedJobCount() const {
            return _queuedJobs.load(std::memory_order_relaxed);
        }

    protected:
        void QueueJob(Job* job) override;
        void QueueJobs(Job** jobs, JPH::uint numJobs) override;
        void FreeJob(Job* job) override;

    private:
        using JobList = JPH::FixedSizeFreeList<Job>;
        class RunQueue;

        Job* AllocateJob(const char* name, JPH::ColorArg color, const JobFunction& function, JPH::uint32 numDependencies);

        ThreadPool* _pool;
        int _maxConcurrency = 1;
        JobList _jobs;
        std::atomic<uint64_t> _queuedJobs{0};
        // The jobs that can run and that no thread has taken; null without workers. The pool's tasks share it, so they may outlive this object
        IntrusivePtr<RunQueue> _runQueue;
    };

}  // namespace BECore
