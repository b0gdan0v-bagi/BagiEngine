#pragma once

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/BodyID.h>
// clang-format on

namespace BECore {

    struct PhysicsJointRecord3D;
    struct PhysicsWorld3DState;

    /**
     * @brief Makes, remakes and removes the constraints of a built world so that they are what the joint components say, ahead of a step
     *
     * The 3D twin of `Internal/PhysicsJointSync.h`. Runs after SyncPhysicsBodyShapes3D(), whose bodies it joins and wakes. The targets of each record
     * are those of the tree now.
     */
    void SyncPhysicsJoints3D(PhysicsWorld3DState& state);

    /// Takes the constraint of @p record out of the world, when it has one, and wakes its bodies. The record keeps the zero of the joint
    void DropPhysicsJoint3D(PhysicsWorld3DState& state, PhysicsJointRecord3D& record);

    /// Drops the constraints on @p body: to be called before it is destroyed or leaves the system, since a constraint holds a pointer to it
    void DropPhysicsJointsOf3D(PhysicsWorld3DState& state, const JPH::BodyID& body);

}  // namespace BECore
