#pragma once

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Collision/Shape/Shape.h>
// clang-format on
#include <cstdint>

namespace BECore {

    class ColliderComponent;
    class SceneNode;

    /**
     * @brief What the contact listener needs to know of a leaf shape: its collider and its place in the layers of the world
     *
     * The record of the collider owns it and its address stays; it is the user data of the leaf Jolt shape (inside the RotatedTranslatedShape), which the
     * listener reads on a worker thread while the world steps. A removed collider's tag is kept until the next step has taken its shape from the body.
     */
    struct ColliderTag3D {
        ColliderComponent* collider = nullptr;
        uint64_t category = 0;  // the bit of the collider's layer
        uint64_t mask = 0;      // the bits of the layers it meets
        // Of a shape of several parts, each a leaf with this tag: contacts and sensors report the collider, not the sub shapes. Read on the main thread only
        bool perCollider = false;
        uint32_t serial = 0;  // given with the tag, unique in the world: the order of the collider among the visitors of a sensor
    };

    /// Whether the two meet, in a contact or a sensor pair: each must be in the other's mask, as in 2D
    inline bool Meets(const ColliderTag3D& first, const ColliderTag3D& second) {
        return (first.category & second.mask) != 0 && (second.category & first.mask) != 0;
    }

    /// The user data of every body of a 3D world: the node of what it was made for, a RigidBodyComponent or a CharacterControllerComponent
    inline uint64_t ToBodyUserData3D(SceneNode& node) {
        return reinterpret_cast<uint64_t>(&node);
    }

    inline SceneNode* GetBodyNode3D(const JPH::Body& body) {
        return reinterpret_cast<SceneNode*>(static_cast<uintptr_t>(body.GetUserData()));
    }

    /// The tag of the leaf shape of @p body that @p id names; null for a shape that carries none
    inline const ColliderTag3D* FindColliderTag3D(const JPH::Body& body, const JPH::SubShapeID& id) {
        return reinterpret_cast<const ColliderTag3D*>(static_cast<uintptr_t>(body.GetShape()->GetSubShapeUserData(id)));
    }

}  // namespace BECore
