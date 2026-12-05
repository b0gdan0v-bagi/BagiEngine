#pragma once

#include <BECore/Types/Types.h>
#include <TaskSystem/ThreadPool.h>
#include <cstddef>
#include <cstdint>

struct b2WorldDef;

namespace BECore {

    /**
     * Box2D's tasks on a ThreadPool: one bridge per world, which it outlives. Each task Box2D hands over is forked to the pool and joined
     * when Box2D asks for its end (ThreadPool::Fork), so a step finishes however busy the pool is and may run on a pool job.
     *
     * Box2D calls the bridge from the thread inside b2World_Step only; worlds with bridges of their own may step at once on one pool.
     *
     * @example
     * Box2dTaskBridge bridge(TaskManager::GetInstance().GetThreadPool());
     * b2WorldDef definition = b2DefaultWorldDef();
     * bridge.ApplyTo(definition, 4);
     * const b2WorldId world = b2CreateWorld(&definition);
     * ...
     * b2DestroyWorld(world);
     */
    class Box2dTaskBridge {
    public:
        /** @param pool null: the world runs on the thread that steps it; otherwise it must outlive the bridge */
        explicit Box2dTaskBridge(ThreadPool* pool) : _pool(pool) {}

        Box2dTaskBridge(const Box2dTaskBridge&) = delete;
        Box2dTaskBridge& operator=(const Box2dTaskBridge&) = delete;
        Box2dTaskBridge(Box2dTaskBridge&&) = delete;
        Box2dTaskBridge& operator=(Box2dTaskBridge&&) = delete;

        /**
         * Sets the worker count and the task callbacks of @p definition, before b2CreateWorld. The count is clamped to
         * [1, B2_MAX_WORKERS] and may exceed the pool's threads. With no pool, a pool without workers or a count of one there are no
         * callbacks and the count is one: with more and no callbacks Box2D would start threads of its own.
         */
        void ApplyTo(b2WorldDef& definition, int workerCount);

        /// Tasks Box2D has handed to the bridge since it was built. For the stepping thread, between steps
        [[nodiscard]] uint64_t GetEnqueuedTaskCount() const {
            return _enqueued;
        }

    private:
        /// B2_MAX_TASKS, the most tasks of one step; every one is finished before the step returns
        static constexpr size_t kTaskSlots = 256;

        struct Slot {
            void (*task)(void*) = nullptr;  // null: the slot is free
            void* context = nullptr;
            ThreadPool::ForkedWork forked{*this};

            void operator()() const {
                task(context);
            }
        };

        static void* EnqueueTask(void (*task)(void*), void* taskContext, void* userContext);
        static void FinishTask(void* userTask, void* userContext);

        ThreadPool* _pool;
        Array<Slot, kTaskSlots> _slots;  // a ring
        size_t _nextSlot = 0;
        uint64_t _enqueued = 0;
    };

}  // namespace BECore
