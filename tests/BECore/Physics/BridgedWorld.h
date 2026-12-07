#pragma once

#include <Physics/Box2dTaskBridge.h>
#include <TaskSystem/ThreadPool.h>
#include <box2d/box2d.h>
#include <cstdint>

namespace BECore::Tests {

    /// The step upstream's determinism scene is stepped with
    inline constexpr float kPhysicsTimeStep = 1.0f / 60.0f;
    inline constexpr int kPhysicsSubSteps = 4;

    /// A Box2D world with the bridge of its tasks, which outlives it. @p pool must outlive this
    class BridgedWorld {
    public:
        BridgedWorld(ThreadPool* pool, int workerCount, bool sleeps = true) : _bridge(pool) {
            b2WorldDef definition = b2DefaultWorldDef();
            definition.enableSleep = sleeps;
            _bridge.ApplyTo(definition, workerCount);
            _id = b2CreateWorld(&definition);
        }
        ~BridgedWorld() {
            b2DestroyWorld(_id);
        }
        BridgedWorld(const BridgedWorld&) = delete;
        BridgedWorld& operator=(const BridgedWorld&) = delete;

        void Step() {
            b2World_Step(_id, kPhysicsTimeStep, kPhysicsSubSteps);
        }

        [[nodiscard]] b2WorldId Id() const {
            return _id;
        }

        [[nodiscard]] uint64_t GetEnqueuedTaskCount() const {
            return _bridge.GetEnqueuedTaskCount();
        }

    private:
        Box2dTaskBridge _bridge;
        b2WorldId _id = b2_nullWorldId;
    };

}  // namespace BECore::Tests
