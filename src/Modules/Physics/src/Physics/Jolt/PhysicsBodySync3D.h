#pragma once

#include <BECore/Types/Types.h>

namespace BECore {

    struct PhysicsBodyRecord3D;
    struct PhysicsWorld3DState;

    /// Destroys the Jolt body of @p record, when it has one
    void DestroyPhysicsBody3D(PhysicsWorld3DState& state, PhysicsBodyRecord3D& record);

    /// Takes in what the nodes of the bodies say, ahead of a step of @p deltaTime: refuses, removes, teleports and drives the bodies Jolt has, and notes where
    /// the others stand. Clears the shapes the colliders of this step add (SyncPhysicsColliders3D)
    void SyncPhysicsBodies3D(PhysicsWorld3DState& state, float deltaTime);

    /// After the colliders: makes the Jolt body of each that has a shape and is not refused, gives one whose shapes changed the new shape and mass, and takes
    /// the body of one left with no shape that no joint names
    void SyncPhysicsBodyShapes3D(PhysicsWorld3DState& state);

    /// Gives the bodies what their components were pushed with, ahead of a step of @p deltaTime, after the bodies of this step are made
    void PushPhysicsBodies3D(PhysicsWorld3DState& state, float deltaTime);

    /// What a step leaves to do before its result is read: driven bodies get their own velocity back, and what touches a changed body wakes
    void SettlePhysicsBodies3D(PhysicsWorld3DState& state);

    /// Writes where the step moved the bodies into the transforms of their nodes
    void WritePhysicsBodies3D(PhysicsWorld3DState& state);

    /// Applies a field of the component of @p record written from outside; an empty @p field is every one that differs from what the body took
    void ApplyPhysicsBodyField3D(PhysicsWorld3DState& state, PhysicsBodyRecord3D& record, StringView field);

    /// The velocities of the fields of the component of @p record into its Jolt body, when it has one
    void ApplyPhysicsBodyVelocities3D(PhysicsWorld3DState& state, PhysicsBodyRecord3D& record);

    /// The velocities a load left in the component of @p record into its Jolt body; kept there while it has none that is switched on
    void ApplyHeldPhysicsBodyVelocities3D(PhysicsWorld3DState& state, PhysicsBodyRecord3D& record);

    /// Takes the Jolt body of @p record out of the simulation, or puts it back with the velocities of the fields of its component
    void SwitchPhysicsBody3D(PhysicsWorld3DState& state, PhysicsBodyRecord3D& record, bool enabled);

}  // namespace BECore
