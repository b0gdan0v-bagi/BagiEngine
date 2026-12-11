#pragma once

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

}  // namespace BECore
