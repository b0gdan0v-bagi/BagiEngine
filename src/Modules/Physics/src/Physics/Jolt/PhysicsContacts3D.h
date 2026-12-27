#pragma once

// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/BodyID.h>
#include <Jolt/Physics/Collision/Shape/SubShapeID.h>
// clang-format on
#include <Physics/PhysicsContacts.h>

namespace BECore {

    struct ColliderTag3D;
    struct PhysicsWorld3DState;

    /// The side of the shape that @p sub names on the body @p bodyId, as the world made them, and the tag of that shape; null (and no side) when the
    /// body or the shape is not one of the world's
    const ColliderTag3D* FindPhysicsContactSide3D(const PhysicsWorld3DState& state, const JPH::BodyID& bodyId, const JPH::SubShapeID& sub, PhysicsContactSide& side);

    /// After a step: turns what the listener noted into the contacts of the world (`state.contacts`) and keeps who is in touch. Ends come first (the pairs
    /// of KeepPhysicsPairsOf, then those Jolt lost), then begins and hits, each kind in the order of the pair's shapes, so the arrays do not depend on the
    /// number of threads. A pair of colliders of which one is made of several parts has one begin, one end and at most one hit a step, however many of
    /// its shapes touch. A touch begun and lost within one world step (several collision steps) has its end at the next read: ends are sent before begins,
    /// so both in one step would leave a listener that counts in touch
    void ReadPhysicsContacts3D(PhysicsWorld3DState& state);

    /// Ends the touches of @p body at the next read of the contacts, under the names they began with. For a body that is taken out of the world or given
    /// another shape: Jolt may say nothing of its pairs (a sleeping one), or something that names the new shape
    void KeepPhysicsPairsOf(PhysicsWorld3DState& state, const JPH::BodyID& body);

    /// Moves the pairs of the bodies KeepPhysicsPairsOf() named to `state.pendingEnds`, body after body in the order of those calls, in one pass for all
    /// of them. Until then `state.touching` still lists them, so whatever reads it calls this first
    void FlushPhysicsPairs3D(PhysicsWorld3DState& state);

    /// Wakes what is in touch with @p body, for one that is moved by setting its place or taken out: Jolt wakes nothing left behind, which would float
    void WakePhysicsPartners(PhysicsWorld3DState& state, const JPH::BodyID& body);

    /// The same for many bodies in one pass over the pairs; @p sortedBodies are their ids with the sequence numbers, ascending
    void WakePhysicsPartners(PhysicsWorld3DState& state, Span<const uint32_t> sortedBodies);

    /// The same for the pairs `state.jointFilter` keeps apart now: Jolt says nothing of one that sleeps
    void KeepExcludedPhysicsPairs(PhysicsWorld3DState& state);

    /// Forgets every contact and touch, and reports no end: for a world that is dropped
    void ClearPhysicsContacts3D(PhysicsWorld3DState& state);

}  // namespace BECore
