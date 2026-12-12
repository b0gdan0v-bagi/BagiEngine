#pragma once

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/BodyID.h>
// clang-format on
#include <BECore/Math/Vec3.h>
#include <Physics/Jolt/PhysicsPose3D.h>

namespace BECore {

    class SceneNode;
    struct PhysicsJointRecord3D;
    struct PhysicsWorld3DState;

    /**
     * @brief Where the anchor @p anchor of @p bodyNode is from the origin of its body, in its space and in metres: the point a collider of that node
     * with this `offset` is centred on
     *
     * @p aboveBody is ComposeAbove3D(bodyNode). Empty when that is not a place Jolt takes, or the scale of the node gives it no body.
     */
    [[nodiscard]] Optional<JPH::Vec3> PlaceJointAnchor3D(const SceneNode& bodyNode, const PhysicsFrame3D& aboveBody, const Vec3& anchor, float unitsPerMeter);

    /**
     * @brief Makes, remakes and removes the constraints of a built world so that they are what the joint components say, ahead of a step
     *
     * The 3D twin of `Internal/PhysicsJointSync.h`. Runs after SyncPhysicsBodyShapes3D(), whose bodies it joins and wakes. The targets of each record
     * are those of the tree now.
     */
    void SyncPhysicsJoints3D(PhysicsWorld3DState& state);

    /// Takes the constraints of @p record out of the world, when it has a joint, and wakes its bodies. The record keeps the zero of the joint
    void DropPhysicsJoint3D(PhysicsWorld3DState& state, PhysicsJointRecord3D& record);

    /// Drops the constraints on @p body: to be called before it is destroyed or leaves the system, since a constraint holds a pointer to it
    void DropPhysicsJointsOf3D(PhysicsWorld3DState& state, const JPH::BodyID& body);

}  // namespace BECore
