#pragma once

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Collision/Shape/Shape.h>
// clang-format on
#include <BECore/Types/Types.h>
#include <Physics/Jolt/PhysicsPose3D.h>

/**
 * @file PhysicsColliderShapes3D.h
 * @brief The shapes of the colliders where their nodes are now, for what shows or picks them without stepping: the debug draw and the pick
 */

namespace BECore {

    class RigidBodyComponent;
    struct PhysicsColliderRecord3D;
    struct PhysicsWorld3DState;

    /// The shape of one collider and the body that carries it, placed from the components
    struct PhysicsPlacedShape3D {
        const JPH::Shape* shape = nullptr;         // in the space of the body
        BodyPose3D pose;                           // of the body, in metres
        const RigidBodyComponent* body = nullptr;  // null for the shape of a character
    };

    /**
     * @brief The shape of the collider of @p record, empty where it takes no part: it is disabled, has no enabled body or character, or a build makes none
     *
     * With a built world the shape is that of the record, as the last step left it, so nothing is cooked. Without one it is the record's preview,
     * made or made anew when what it is made of changed; no step reads what that writes, and nothing is logged.
     */
    [[nodiscard]] Optional<PhysicsPlacedShape3D> PlaceColliderShape3D(PhysicsWorld3DState& state, PhysicsColliderRecord3D& record, float unitsPerMeter);

    /// Drops the cooks that no preview comes from any more, where one was asked for since the last call
    void PrunePhysicsPreview3D(PhysicsWorld3DState& state);

    /// Lets go of the shapes and models that were made without a world
    void ReleasePhysicsPreview3D(PhysicsWorld3DState& state);

}  // namespace BECore
