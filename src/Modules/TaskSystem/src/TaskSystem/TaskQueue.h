#pragma once

#include <BECore/Threading/ConditionVariable.h>
#include <BECore/Threading/LockGuards.h>
#include <BECore/Threading/Mutex.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <TaskSystem/MoveRing.h>
#include <atomic>
#include <cstddef>
#include <utility>

namespace BECore {

    /**
     * Thread-safe queue of jobs, one per worker of a ThreadPool: TryPop takes the oldest job, TrySteal the newest, and neither
     * waits (the idle wait is the pool's).
     */
    class TaskQueue {
    public:
        /// Move-only: a task owns its captures (a handle, a UniquePtr) and is moved from queue to queue, never copied.
        using TaskFunc = MoveOnlyFunction<void()>;

        TaskQueue() = default;
        ~TaskQueue() = default;

        TaskQueue(const TaskQueue&) = delete;
        TaskQueue& operator=(const TaskQueue&) = delete;
        TaskQueue(TaskQueue&&) = delete;
        TaskQueue& operator=(TaskQueue&&) = delete;

        void Push(TaskFunc task) {
            bool popWaits = false;
            {
                LockGuard lock(_mutex);
                _tasks.PushBack(std::move(task));
                popWaits = _waiters > 0;
            }
            if (popWaits) {
                _condition.notify_one();
            }
        }

        /**
         * Blocks until a job is queued or the queue is stopped. After Stop() it still hands out what is queued and returns false
         * only when the queue is empty.
         */
        [[deprecated("use TryPop")]] bool Pop(TaskFunc& task) {
            UniqueLock lock(_mutex);
            ++_waiters;
            _condition.wait(lock, [this] { return !_tasks.Empty() || _stopped.load(std::memory_order_acquire); });
            --_waiters;

            if (_stopped.load(std::memory_order_acquire) && _tasks.Empty()) {
                return false;
            }

            task = _tasks.PopFront();
            return true;
        }

        /** Takes the oldest job without waiting. */
        bool TryPop(TaskFunc& task) {
            LockGuard lock(_mutex);
            if (_tasks.Empty()) {
                return false;
            }
            task = _tasks.PopFront();
            return true;
        }

        /** Takes the newest job without waiting (the other end from TryPop: work stealing). */
        bool TrySteal(TaskFunc& task) {
            LockGuard lock(_mutex);
            if (_tasks.Empty()) {
                return false;
            }
            task = _tasks.PopBack();
            return true;
        }

        [[deprecated("unused by the engine, removed in the next major release")]] void Stop() {
            {
                // The flag is part of the predicate of Pop's wait: it changes under the mutex, otherwise a
                // worker between the predicate check and the block misses the wakeup and sleeps forever.
                LockGuard lock(_mutex);
                _stopped.store(true, std::memory_order_release);
            }
            _condition.notify_all();
        }

        [[deprecated("unused by the engine, removed in the next major release")]] [[nodiscard]] bool IsStopped() const {
            return _stopped.load(std::memory_order_acquire);
        }

        [[nodiscard]] size_t Size() const {
            LockGuard lock(_mutex);
            return _tasks.Size();
        }

        [[nodiscard]] bool Empty() const {
            LockGuard lock(_mutex);
            return _tasks.Empty();
        }

        void Clear() {
            LockGuard lock(_mutex);
            _tasks.Clear();
        }

    private:
        Detail::MoveRing<TaskFunc> _tasks;
        mutable Mutex _mutex{BE_LOCK_SITE("Task queue")};
        ConditionVariable _condition;
        size_t _waiters = 0;  // threads inside Pop, under _mutex
        std::atomic<bool> _stopped{false};
    };

}  // namespace BECore
