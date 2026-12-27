#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>

/**
 * @file PhysicsPath3D.h
 * @brief What PhysicsWorld3D::FindPath() takes (`Physics/Jolt/Navigation/CLAUDE.md`)
 */

namespace BECore {

    /**
     * @brief The walker a path is found for, and how finely; lengths are in scene units, `maxSlope` in degrees
     *
     * The walker is a capsule of `radius` and `height`, from end to end, which walks up and down `stepHeight` and slopes up to `maxSlope`, as a
     * CharacterControllerComponent does. A script gives these as a table, whose keys are the field names.
     */
    struct PhysicsPathOptions {
        BE_CLASS(PhysicsPathOptions)

        /// The layers the options hold without the heap
        static constexpr size_t kInlineLayers = 4;

        BE_REFLECT_FIELD float radius = 0.3f;
        BE_REFLECT_FIELD float height = 1.8f;
        BE_REFLECT_FIELD float stepHeight = 0.4f;
        BE_REFLECT_FIELD float maxSlope = 50.0f;
        BE_REFLECT_FIELD float reach = 0.0f;                             // how near the target ends a path, horizontally; 0 is the radius and half a metre
        BE_REFLECT_FIELD float cellSize = 0.0f;                          // of the grid; 0 is the radius
        BE_REFLECT_FIELD SmallVector<PoolString, kInlineLayers> layers;  // only the colliders of these are met; empty is every layer
    };

}  // namespace BECore
