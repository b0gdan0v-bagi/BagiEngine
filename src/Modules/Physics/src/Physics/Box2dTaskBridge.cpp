#include "Box2dTaskBridge.h"

#include <Physics/Box2dRuntime.h>
#include <box2d/constants.h>
#include <box2d/types.h>

namespace BECore {

    void Box2dTaskBridge::ApplyTo(b2WorldDef& definition, int workerCount) {
        static_assert(kTaskSlots == B2_MAX_TASKS);
        Box2dRuntime::Install();

        const bool forks = _pool != nullptr && _pool->GetThreadCount() > 0 && workerCount > 1;
        definition.workerCount = forks ? std::min(workerCount, B2_MAX_WORKERS) : 1;
        definition.enqueueTask = forks ? &EnqueueTask : nullptr;
        definition.finishTask = forks ? &FinishTask : nullptr;
        definition.userTaskContext = forks ? this : nullptr;
    }

    void* Box2dTaskBridge::EnqueueTask(void (*task)(void*), void* taskContext, void* userContext) {
        Box2dTaskBridge& bridge = *static_cast<Box2dTaskBridge*>(userContext);
        Slot& slot = bridge._slots[bridge._nextSlot];
        ASSERT(slot.task == nullptr, "Box2D has more unfinished tasks than the bridge has slots");
        bridge._nextSlot = (bridge._nextSlot + 1) % kTaskSlots;
        ++bridge._enqueued;

        slot.task = task;
        slot.context = taskContext;
        bridge._pool->Fork(slot.forked);
        return &slot;
    }

    void Box2dTaskBridge::FinishTask(void* userTask, void* userContext) {
        Slot& slot = *static_cast<Slot*>(userTask);
        static_cast<Box2dTaskBridge*>(userContext)->_pool->Join(slot.forked);
        slot.task = nullptr;
    }

}  // namespace BECore
