#pragma once

#include <BECore/Types/Types.h>
#include <Physics/PhysicsContacts.h>
#include <cstdint>

namespace BECore {

    class ColliderComponent;
    struct PhysicsColliderRecord3D;
    struct PhysicsWorld3DState;

    /// What a sensor has in it: a shape of a collider that overlaps its own. The sides are kept as they were when it came in, so the end names them though
    /// a collider or a body has gone since
    struct PhysicsVisitor3D {
        uint32_t body = 0;  // the body's index and sequence number (JPH::BodyID), so a reused index is another body
        // Which shape of the body: its sub shape (JPH::SubShapeID), or for a collider of several parts its ColliderTag3D::serial above all sub
        // shapes, so that it is one visitor whichever of its parts are in the sensor
        uint64_t shape = 0;
        PhysicsContactSide sensor;
        PhysicsContactSide visitor;
    };

    /// A shape found in a sensor, before it is compared with the visitors the sensor had
    struct PhysicsSensorHit3D {
        uint32_t body = 0;
        uint64_t shape = 0;  // as PhysicsVisitor3D's
        uint32_t sub = 0;    // the sub shape that was hit
        ColliderComponent* collider = nullptr;
    };

    /**
     * @brief After a step and its write-back: asks what each sensor of the world overlaps and adds SensorBegin and SensorEnd to `state.contacts`
     *
     * A sensor is no Jolt body (`Physics/Jolt/CLAUDE.md`, "3D world"): its shape is placed on the pose its owner's body has now and put to the narrow
     * phase, so what it sees does not depend on the number of threads. The visitors of each sensor are kept sorted by (body, shape); what is new
     * begins, what is gone ends, and the ends of sensors that were removed come first. Needs the contacts of the step cleared (ReadPhysicsContacts3D).
     */
    void UpdatePhysicsSensors3D(PhysicsWorld3DState& state);

    /// Hands the visitors of @p record to the next UpdatePhysicsSensors3D as ends: for a sensor that is removed
    void EndPhysicsSensorVisitors3D(PhysicsWorld3DState& state, PhysicsColliderRecord3D& record);

    /// Forgets the visitors and the ends still to come, and reports none: for a world that is dropped
    void ClearPhysicsSensors3D(PhysicsWorld3DState& state);

}  // namespace BECore
