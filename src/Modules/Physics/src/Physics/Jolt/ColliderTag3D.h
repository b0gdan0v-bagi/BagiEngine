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
    };

    /// The tag of the leaf shape of @p body that @p id names; null for a shape that carries none
    inline const ColliderTag3D* FindColliderTag3D(const JPH::Body& body, const JPH::SubShapeID& id) {
        return reinterpret_cast<const ColliderTag3D*>(static_cast<uintptr_t>(body.GetShape()->GetSubShapeUserData(id)));
    }

}  // namespace BECore
