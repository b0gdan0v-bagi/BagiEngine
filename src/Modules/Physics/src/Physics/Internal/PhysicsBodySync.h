#pragma once

#include <BECore/Types/Types.h>
#include <box2d/id.h>

namespace BECore {

    struct PhysicsBodyRecord;
    struct PhysicsWorld2DState;

    /// Destroys @p body, when it is there, with its shapes
    void DestroyPhysicsBody(PhysicsWorld2DState& state, b2BodyId body);

    /// Makes, removes, teleports and drives the Box2D bodies of a built world so that they are what their nodes say, ahead of a step of @p deltaTime
    void SyncPhysicsBodies(PhysicsWorld2DState& state, float deltaTime);

    /// Gives the bodies what their components were pushed with, ahead of a step of @p deltaTime, after the shapes, which give a body its mass, are made
    void PushPhysicsBodies(PhysicsWorld2DState& state, float deltaTime);

    /// What a step leaves to do before its result is read: driven bodies get their own velocity back, and what touches a changed body wakes
    void SettlePhysicsBodies(PhysicsWorld2DState& state);

    /// Writes where the step moved the bodies into the transforms of their nodes
    void WritePhysicsBodies(PhysicsWorld2DState& state);

    /// Applies a field of the component of @p record written from outside; an empty @p field is every one that differs from what the body took
    void ApplyPhysicsBodyField(PhysicsWorld2DState& state, PhysicsBodyRecord& record, StringView field);

    /// The velocities of the fields of the component of @p record into its body, which is there
    void ApplyPhysicsBodyVelocities(PhysicsWorld2DState& state, PhysicsBodyRecord& record);

    /// The velocities a load left in the component of @p record into its body, which is there and switched on
    void ApplyHeldPhysicsBodyVelocities(PhysicsWorld2DState& state, PhysicsBodyRecord& record);

}  // namespace BECore
