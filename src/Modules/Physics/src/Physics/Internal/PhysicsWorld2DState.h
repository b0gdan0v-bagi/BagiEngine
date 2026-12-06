#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <Physics/Box2dTaskBridge.h>
#include <Physics/Internal/PhysicsLayers.h>
#include <Physics/Internal/PhysicsRecords.h>
#include <box2d/id.h>
#include <box2d/math_functions.h>
#include <cstdint>

namespace BECore {

    class ColliderComponent;
    class PhysicsWorld2DComponent;
    class RigidBodyComponent;

    struct PhysicsBodyRecord {
        RigidBodyComponent* component = nullptr;
        b2BodyId body = b2_nullBodyId;
        b2Rot rotation = b2Rot_identity;  // of the body, as last taken from the transform or given to it
    };

    struct PhysicsColliderRecord {
        ColliderComponent* component = nullptr;
        b2ShapeId shape = b2_nullShapeId;  // stays behind, invalid, when Box2D destroys it with its body
    };

    /// What a PhysicsWorld2D holds
    struct PhysicsWorld2DState {
        Vector<PhysicsWorld2DComponent*> worlds;  // in the order they registered; the first one runs the world
        PhysicsRecords<PhysicsBodyRecord> bodies;
        PhysicsRecords<PhysicsColliderRecord> colliders;
        PhysicsLayers layers;
        UniquePtr<Box2dTaskBridge> bridge;  // of the world, which it outlives
        b2WorldId world = b2_nullWorldId;
        float unitsPerMeter = 0.0f;  // of the built world, as subSteps
        int32_t subSteps = 0;
        uint32_t threads = 0;  // PhysicsWorld2D::SetThreadCount()
        bool buildFailureReported = false;
    };

}  // namespace BECore
