#pragma once

#include <BECore/Math/Vec3.h>
#include <cstdint>

namespace BECore {

    class ColliderComponent;

    /// A shape a query met, before the caller is told of it
    struct PhysicsQueryRawHit3D {
        float fraction = 0.0f;  // of the cast; 0 for an overlap
        uint32_t body = 0;
        uint32_t sub = 0;  // of the shape in the body
        ColliderComponent* collider = nullptr;
        float depth = 0.0f;  // how far an overlap reaches in, in metres: of the sub shapes of a collider the deepest is told
        Vec3 point;          // of a shape query, in metres
        Vec3 normal;         // of a shape query, towards the caster
    };

}  // namespace BECore
