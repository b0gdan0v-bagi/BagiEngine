#pragma once

// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/BodyID.h>
// clang-format on

namespace BECore {

    struct PhysicsWorld3DState;

    /// After a step: turns what the listener noted into the contacts of the world (`state.contacts`) and keeps who is in touch. Ends come first (the pairs
    /// of KeepPhysicsPairsOf, then those Jolt lost), then begins and hits, each kind in the order of the pair's shapes, so the arrays do not depend on the
    /// number of threads
    void ReadPhysicsContacts3D(PhysicsWorld3DState& state);

    /// Ends the touches of @p body at the next read of the contacts, under the names they began with. For a body that is taken out of the world or given
    /// another shape: Jolt may say nothing of its pairs (a sleeping one), or something that names the new shape
    void KeepPhysicsPairsOf(PhysicsWorld3DState& state, const JPH::BodyID& body);

    /// Forgets every contact and touch, and reports no end: for a world that is dropped
    void ClearPhysicsContacts3D(PhysicsWorld3DState& state);

}  // namespace BECore
