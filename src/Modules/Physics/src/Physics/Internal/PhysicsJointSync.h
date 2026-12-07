#pragma once

namespace BECore {

    struct PhysicsJointRecord;
    struct PhysicsWorld2DState;

    /**
     * @brief Makes, updates and removes the joints of a built world so that they are what the joint components say, ahead of a step
     *
     * Runs after SyncPhysicsBodies() and SyncPhysicsColliders(), whose bodies it joins and wakes. The targets of each record are those of the tree now.
     */
    void SyncPhysicsJoints(PhysicsWorld2DState& state);

    /// Destroys the joint of @p record, when it has one; two bodies that overlap then meet again
    void DestroyPhysicsJoint(PhysicsJointRecord& record);

}  // namespace BECore
