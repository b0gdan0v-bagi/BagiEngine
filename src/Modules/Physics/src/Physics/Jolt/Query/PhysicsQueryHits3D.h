#pragma once

#include <cstdint>

namespace BECore {

    class ColliderComponent;

    /// A shape a query met, before the caller is told of it
    struct PhysicsQueryRawHit3D {
        float fraction = 0.0f;  // of the cast
        uint32_t body = 0;
        uint32_t sub = 0;  // of the shape in the body
        ColliderComponent* collider = nullptr;
    };

}  // namespace BECore
