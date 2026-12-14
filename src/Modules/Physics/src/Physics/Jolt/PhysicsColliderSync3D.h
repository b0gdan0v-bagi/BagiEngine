#pragma once

namespace BECore {

    struct PhysicsWorld3DState;

    /// Makes the Jolt shape of each collider that is enabled, has a body that is not refused and a shape it can hold, anew where its placement or a field
    /// changed, and hands the shapes to the records of their bodies (`nextShapes`, in the order of the colliders). Runs after SyncPhysicsBodies3D() and
    /// before SyncPhysicsBodyShapes3D()
    void SyncPhysicsColliders3D(PhysicsWorld3DState& state);

}  // namespace BECore
