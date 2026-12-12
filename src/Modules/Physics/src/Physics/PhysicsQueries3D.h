#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>

/**
 * @file PhysicsQueries3D.h
 * @brief What the queries of a PhysicsWorld3D take and answer (`Physics/Jolt/Query/CLAUDE.md`); distances and points are in scene units
 */

namespace BECore {

    class ColliderComponent;
    class SceneNode;

    /// Which colliders a query may report
    struct PhysicsQueryFilter {
        Span<const PoolString> layers;          // the layer of the collider is one of these; empty is every layer
        const SceneNode* ignoreBody = nullptr;  // the node of a RigidBodyComponent whose body is left out: that of the caster
    };

    /// One collider a query met. The pointers are valid until the tree or the world changes
    struct PhysicsQueryHit {
        ColliderComponent* collider = nullptr;
        SceneNode* node = nullptr;      // of the collider
        SceneNode* bodyNode = nullptr;  // of the RigidBodyComponent whose body the shape is on
        Vec3 point;                     // on the collider
        Vec3 normal;                    // of its surface there, of length 1, towards the caster
        float distance = 0.0f;          // along the cast
    };

}  // namespace BECore
