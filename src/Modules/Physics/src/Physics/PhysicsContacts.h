#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Utils/EnumUtils.h>
#include <Physics/Components/ColliderComponent.h>
#include <cstdint>

namespace BECore {

    /// What happened between two shapes in a step; Hit is a touch that closed faster than `hitSpeedThreshold` of the world
    CORE_ENUM(PhysicsContactKind, uint8_t, BeginTouch, EndTouch, Hit, SensorBegin, SensorEnd)

    /// One of the two shapes of a contact. It holds its objects, so one that has left the tree can still be read; keep none past the scene
    struct PhysicsContactSide {
        IntrusivePtr<ColliderComponent> collider;
        IntrusivePtr<SceneNode> node;      // of the collider
        IntrusivePtr<SceneNode> bodyNode;  // of the RigidBodyComponent whose body the shape was on
        bool sensor = false;               // the shape was one, whatever the collider says by now
    };

    /// For the sensor kinds `a` is the sensor and `b` what entered or left it; for the others the order says nothing
    struct PhysicsContact {
        PhysicsContactSide a;
        PhysicsContactSide b;
        Vec3 point;                  // in scene units; BeginTouch and Hit only
        Vec3 normal;                 // from a to b; BeginTouch and Hit only
        float approachSpeed = 0.0f;  // in scene units per second; Hit only
    };

}  // namespace BECore
