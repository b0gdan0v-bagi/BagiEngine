#pragma once

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Geometry/AABox.h>
#include <Jolt/Math/Vec3.h>
#include <Jolt/Physics/Collision/TransformedShape.h>
// clang-format on
#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <cstdint>

/**
 * @file RopeCollision3D.h
 * @brief What a rope meets of a 3D world: the static and kinematic colliders near it, and the way out of them (`CLAUDE.md` of this folder)
 */

namespace BECore {

    struct PhysicsWorld3DState;

    /// A leaf shape a rope can meet in one step
    struct RopeObstacle3D {
        JPH::TransformedShape shape;
        JPH::AABox bounds;
    };

    /// One overlap of the sphere of a rope with an obstacle
    struct RopeContact3D {
        uint32_t sub = 0;  // of the shape in the body
        JPH::Vec3 normal;  // out of the obstacle
        float depth = 0.0f;
    };

    /// The obstacles of one rope in one step; a world keeps one for all its ropes, so that a steady step allocates nothing
    class RopeObstacles3D {
    public:
        /// Takes the shapes of the built world of @p state that reach into @p reach, of the colliders in one of @p layers (every layer for none)
        void Gather(const PhysicsWorld3DState& state, const JPH::AABox& reach, Span<const PoolString> layers);

        /// How far to move a sphere of @p radius at @p point to take it out of the obstacles, in metres; zero when it is in none
        [[nodiscard]] JPH::Vec3 PushOut(const JPH::Vec3& point, float radius);

        /// Lets the shapes go, which the obstacles hold a reference to
        void Clear() {
            _obstacles.clear();
        }

    private:
        Vector<RopeObstacle3D> _obstacles;  // sorted by (body, sub shape)
        Vector<RopeContact3D> _contacts;    // scratch of PushOut()
    };

}  // namespace BECore
