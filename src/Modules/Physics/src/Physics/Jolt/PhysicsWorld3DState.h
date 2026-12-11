#pragma once

#include <BECore/Types/Types.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Internal/PhysicsRecords.h>
#include <Physics/Internal/PhysicsRules.h>
#include <Physics/Jolt/JoltWorld.h>
#include <cstdint>

namespace BECore {

    class ColliderComponent;
    class PhysicsWorld3DComponent;

    struct PhysicsBodyRecord3D {
        RigidBodyComponent* component = nullptr;
        RigidBodyType type = RigidBodyType::Dynamic;  // as the structure was last read: a write of the type reads it again
        bool underMovingBody = false;                 // as the tree was when its structure was last read
    };

    struct PhysicsColliderRecord3D {
        ColliderComponent* component = nullptr;
        RigidBodyComponent* owner = nullptr;  // as the tree was when its structure was last read
        bool stale = true;                    // to be made again whatever its placement says
    };

    /// What a PhysicsWorld3D holds
    struct PhysicsWorld3DState {
        Vector<PhysicsWorld3DComponent*> worlds;  // in the order they registered; the first one runs the world
        PhysicsRecords<PhysicsBodyRecord3D, true> bodies;
        PhysicsRecords<PhysicsColliderRecord3D, true> colliders;
        JoltWorld world;
        PhysicsWorld3DValues built;  // of the built world: a change of one of them builds it anew
        uint64_t stepCount = 0;
        uint32_t threads = 0;              // PhysicsWorld3D::SetThreadCount()
        uint64_t seenMoveCount = 0;        // Scene::GetMoveCount() when the structure was last read
        bool structureStale = true;        // bodies or colliders came, left or changed their type: who owns what is read again
        bool conflictReported = false;     // the scene has both kinds of world component, and that was logged
        bool updateErrorReported = false;  // Jolt dropped contacts of a step, and that was logged
    };

}  // namespace BECore
