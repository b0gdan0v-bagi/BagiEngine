#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

/**
 * @file ColliderHandles.h
 * @brief What an editor draws and drags to resize a box, sphere or capsule collider, in scene units (`Physics/CLAUDE.md`, "Editor handles")
 */

namespace BECore {

    class ColliderComponent;

    /// Which grip of a collider: the way it lies from the centre along the axes of the node, each -1, 0 or 1
    struct ColliderHandleId {
        int8_t x = 0;
        int8_t y = 0;

        [[nodiscard]] bool operator==(const ColliderHandleId&) const = default;
    };

    struct ColliderHandle {
        ColliderHandleId id;
        Vec2 position;
    };

    CORE_ENUM(ColliderOutlineKind, uint8_t, Box, Circle, Capsule)

    inline constexpr size_t kMaxColliderHandles = 8;

    /// The shape a world would make of a collider, with the grips that resize it
    struct ColliderOutline {
        ColliderOutlineKind kind = ColliderOutlineKind::Box;
        Array<Vec2, 4> corners{};  // of a Box, in order round it
        Vec2 center1;              // of a Circle its centre; of a Capsule the ends of its segment
        Vec2 center2;
        float radius = 0.0f;  // of a Circle and a Capsule
        FixedVector<ColliderHandle, kMaxColliderHandles> handles;
    };

    /// The sizes of a collider as it stores them, where a 0 fits the box of the node. A field the collider has not is 0
    struct ColliderDimensions {
        Vec3 size;
        float radius = 0.0f;
        float height = 0.0f;

        [[nodiscard]] bool operator==(const ColliderDimensions& other) const {
            return size.x == other.size.x && size.y == other.size.y && size.z == other.size.z && radius == other.radius && height == other.height;
        }
    };

    struct ColliderDragOptions {
        float snapStep = 0.0f;    // the dragged dimension is a multiple of it; 0 for none
        bool keepAspect = false;  // of the sides of a box dragged by a corner
    };

    /// Empty for a collider without handles: a polygon, a chain, a class of a game
    [[nodiscard]] Optional<ColliderDimensions> ReadColliderDimensions(const ColliderComponent& collider);

    /// Stores the sizes of @p dimensions the collider has; one that already holds its value is not written, so its shape is not remade
    void WriteColliderDimensions(ColliderComponent& collider, const ColliderDimensions& dimensions);

    /**
     * @brief The outline and the handles of @p collider, whose node is in a tree; empty without handles and where no shape would be made
     *
     * Read from the components alone, enabled or not: a collider without a body above is placed as if its node had one. Nothing is logged.
     */
    [[nodiscard]] Optional<ColliderOutline> OutlineCollider(const ColliderComponent& collider);

    /**
     * @brief The sizes that bring the handle @p handle of @p collider to @p point, counted from @p from, the sizes at the start of the drag
     *
     * A size the handle does not drag is that of @p from. A dragged one is never 0 or less, which would mean another thing: it stops at the
     * least that still gives a shape. Empty where the collider has no such handle or no place, and for a point that is not a number.
     */
    [[nodiscard]] Optional<ColliderDimensions> DragColliderHandle(const ColliderComponent& collider, const ColliderDimensions& from, ColliderHandleId handle, Vec2 point,
                                                                  const ColliderDragOptions& options = {});

}  // namespace BECore
