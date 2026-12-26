#pragma once

#include <BECore/Math/Quat.h>
#include <BECore/Math/Vec3.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <Physics/Components/ColliderComponent.h>
#include <cstdint>

/**
 * @file PhysicsQueries3D.h
 * @brief What the queries of a PhysicsWorld3D take and answer (`Physics/Jolt/Query/CLAUDE.md`); distances and points are in scene units
 *
 * A script gives and gets these as tables, whose keys are the field names.
 */

namespace BECore {

    class SceneNode;

    CORE_ENUM(PhysicsQueryShapeKind, uint8_t, Sphere, Box, Capsule)

    /**
     * @brief The volume that a shape cast moves and an overlap asks about; C++ makes it by one of the three factories
     *
     * Sizes are in scene units and mean what those of the collider of the same name do; the place is given to the query and is that of the centre.
     * A radius or a side too small for Jolt is raised to the least it holds. One that is not a positive number, a height below 0 and a huge size make a
     * query that meets nothing.
     */
    struct PhysicsQueryShape {
        BE_CLASS(PhysicsQueryShape)

        [[nodiscard]] static PhysicsQueryShape Sphere(float radius) {
            PhysicsQueryShape shape;
            shape.radius = radius;
            return shape;
        }
        /// @p size is the full sides, along the axes that @p rotation turns
        [[nodiscard]] static PhysicsQueryShape Box(const Vec3& size, const Quat& rotation = {}) {
            PhysicsQueryShape shape;
            shape.kind = PhysicsQueryShapeKind::Box;
            shape.size = size;
            shape.rotation = rotation;
            return shape;
        }
        /// @p height is from end to end along the Y axis that @p rotation turns; one of 0 up to twice the radius leaves a sphere
        [[nodiscard]] static PhysicsQueryShape Capsule(float radius, float height, const Quat& rotation = {}) {
            PhysicsQueryShape shape;
            shape.kind = PhysicsQueryShapeKind::Capsule;
            shape.radius = radius;
            shape.height = height;
            shape.rotation = rotation;
            return shape;
        }

        BE_REFLECT_FIELD PhysicsQueryShapeKind kind = PhysicsQueryShapeKind::Sphere;
        BE_REFLECT_FIELD Vec3 size;            // of a box
        BE_REFLECT_FIELD float radius = 0.0f;  // of a sphere and a capsule
        BE_REFLECT_FIELD float height = 0.0f;  // of a capsule
        BE_REFLECT_FIELD Quat rotation;
    };

    /// Which colliders a query may report
    struct PhysicsQueryFilter {
        BE_CLASS(PhysicsQueryFilter)

        /// The layers a filter holds without the heap
        static constexpr size_t kInlineLayers = 4;

        BE_REFLECT_FIELD SmallVector<PoolString, kInlineLayers> layers;  // the layer of the collider is one of these; empty is every layer
        BE_REFLECT_FIELD const SceneNode* ignoreBody = nullptr;          // a RigidBodyComponent's or CharacterControllerComponent's node, whose body is left out: the caster's
    };

    /// One collider a query met. The pointers are valid until the tree or the world changes
    struct PhysicsQueryHit {
        BE_CLASS(PhysicsQueryHit)

        BE_REFLECT_FIELD ColliderComponent* collider = nullptr;
        BE_REFLECT_FIELD SceneNode* node = nullptr;      // of the collider
        BE_REFLECT_FIELD SceneNode* bodyNode = nullptr;  // of the RigidBodyComponent or CharacterControllerComponent whose body the shape is on
        BE_REFLECT_FIELD Vec3 point;                     // on the collider
        BE_REFLECT_FIELD Vec3 normal;                    // of length 1, out of the collider towards the caster
        BE_REFLECT_FIELD float distance = 0.0f;          // how far the cast had gone; 0 for an overlap
    };

}  // namespace BECore
