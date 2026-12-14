#include "JoltJobSystem.h"

#include <Physics/Jolt/JoltRuntime.h>
#include <bit>
#include <thread>

namespace BECore {

    /// Where a job waits for a thread of the pool. A job the waiting thread has run stays here until a task of the pool pops it or the next
    /// wait for a barrier removes it, so a pool whose workers are busy cannot hold every job of the job system
    class JoltJobSystem::RunQueue : public RefCountedAtomic {
    public:
        explicit RunQueue(size_t capacity) : _ring(capacity, nullptr) {}

        /// Takes a reference of @p job. There is room: every entry holds a job, and the job system has as many jobs as the ring has places
        void Push(Job* job) {
            LockGuard lock(_mutex);
            ASSERT(_count < _ring.size(), "More jobs wait than the job system has");
            job->AddRef();
            _ring[(_head + _count) % _ring.size()] = job;
            ++_count;
        }

        /// What a task of the pool does: the oldest waiting job, if some thread has not run it already
        void RunOne() {
            Job* job = nullptr;
            {
                LockGuard lock(_mutex);
                if (_closed || _count == 0) {
                    return;
                }
                job = _ring[_head];
                _head = (_head + 1) % _ring.size();
                --_count;
                ++_running;
            }
            job->Execute();
            // The last use of the job system by this task: Close waits for it
            job->Release();
            LockGuard lock(_mutex);
            --_running;
        }

        /// Releases the entries whose job is done. A job is freed under the lock: its function is destroyed there, and Jolt's take no lock of ours
        void RemoveDone() {
            LockGuard lock(_mutex);
            size_t kept = 0;
            for (size_t i = 0; i < _count; ++i) {
                Job* const job = _ring[(_head + i) % _ring.size()];
                if (job->IsDone()) {
                    job->Release();
                } else {
                    _ring[(_head + kept) % _ring.size()] = job;
                    ++kept;
                }
            }
            _count = kept;
        }

        /// Stops the tasks, waits for the one that runs a job and releases what waits
        void Close() {
            for (;;) {
                {
                    LockGuard lock(_mutex);
                    _closed = true;
                    if (_running == 0) {
                        break;
                    }
                }
                std::this_thread::yield();
            }
            LockGuard lock(_mutex);
            for (; _count > 0; --_count) {
                _ring[_head]->Release();
                _head = (_head + 1) % _ring.size();
            }
        }

    private:
        Mutex _mutex{BE_LOCK_SITE("Jolt jobs")};
        Vector<Job*> _ring;
        size_t _head = 0;
        size_t _count = 0;
        size_t _running = 0;  // tasks between their pop and the release of their job
        bool _closed = false;
    };

    JoltJobSystem::JoltJobSystem(ThreadPool* pool, JPH::uint maxJobs, JPH::uint maxBarriers) : _pool(pool != nullptr && pool->GetThreadCount() > 0 ? pool : nullptr) {
        JoltRuntime::Install();
        _maxConcurrency = static_cast<int>(_pool != nullptr ? _pool->GetThreadCount() : 0) + 1;
        Init(maxBarriers);
        // Jolt's free list takes whole pages of a power of two
        const JPH::uint jobs = std::bit_ceil(maxJobs);
        _jobs.Init(jobs, jobs);
        if (_pool != nullptr) {
            _runQueue = New<RunQueue>(jobs);
        }
    }

    JoltJobSystem::~JoltJobSystem() {
        if (_runQueue) {
            _runQueue->Close();
        }
    }

    void JoltJobSystem::WaitForJobs(Barrier* barrier) {
        JobSystemWithBarrier::WaitForJobs(barrier);
        if (_runQueue) {
            _runQueue->RemoveDone();
        }
    }

    JoltJobSystem::Job* JoltJobSystem::AllocateJob(const char* name, JPH::ColorArg color, const JobFunction& function, JPH::uint32 numDependencies) {
        bool reported = false;
        for (;;) {
            const JPH::uint32 index = _jobs.ConstructObject(name, color, this, function, numDependencies);
            if (index != JobList::cInvalidObjectIndex) {
                return &_jobs.Get(index);
            }
            // Jobs come back as the step goes on, so waiting ends unless maxJobs is below what one step needs
            if (!reported) {
                reported = true;
                ASSERT(false, "The job system has no free job: raise maxJobs");
            }
            std::this_thread::yield();
        }
    }

    JPH::JobHandle JoltJobSystem::CreateJob(const char* name, JPH::ColorArg color, const JobFunction& function, JPH::uint32 numDependencies) {
        Job* const job = AllocateJob(name, color, function, numDependencies);
        // The handle keeps a reference: the job is queued below and may be done before this returns
        JobHandle handle(job);
        if (numDependencies == 0) {
            QueueJob(job);
        }
        return handle;
    }

    void JoltJobSystem::CreateJobs(const char* name, JPH::ColorArg color, const JobFunction& function, JobHandle* outJobs, JPH::uint32 numJobs, JPH::uint32 numDependencies) {
        for (JPH::uint32 i = 0; i < numJobs; ++i) {
            outJobs[i] = JobHandle(AllocateJob(name, color, function, numDependencies));
        }
        if (numDependencies == 0) {
            static_assert(sizeof(JobHandle) == sizeof(Job*));
            QueueJobs(reinterpret_cast<Job**>(outJobs), numJobs);
        }
    }

    void JoltJobSystem::QueueJob(Job* job) {
        if (!_runQueue || _pool->IsStopped()) {
            job->Execute();
            return;
        }
        // The task a thread of the pool gets takes the oldest waiting job, not this one: Job::Execute runs a job once, so a job that the
        // waiting thread ran first is no more than a wasted entry
        _runQueue->Push(job);
        _queuedJobs.fetch_add(1, std::memory_order_relaxed);
        _pool->Submit([queue = _runQueue] { queue->RunOne(); });
    }

    void JoltJobSystem::QueueJobs(Job** jobs, JPH::uint numJobs) {
        for (JPH::uint i = 0; i < numJobs; ++i) {
            QueueJob(jobs[i]);
        }
    }

    void JoltJobSystem::FreeJob(Job* job) {
        _jobs.DestructObject(job);
    }

}  // namespace BECore
