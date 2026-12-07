#pragma once

namespace BECore {

    struct PhysicsColliderRecord;
    struct PhysicsWorld2DState;

    /**
     * @brief Makes, removes and remakes the shapes of a built world so that they are what the colliders and their nodes say, ahead of a step
     *
     * Runs after SyncPhysicsBodies(), whose bodies and what was read of their nodes it takes. The owner of each record is that of the tree now.
     */
    void SyncPhysicsColliders(PhysicsWorld2DState& state);

    /// Destroys the shape of @p record, when it has one; false when it had none
    bool DestroyPhysicsShape(PhysicsWorld2DState& state, PhysicsColliderRecord& record);

}  // namespace BECore
