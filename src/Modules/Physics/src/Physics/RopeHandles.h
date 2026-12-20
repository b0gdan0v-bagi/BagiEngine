#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Types/Types.h>
#include <Physics/Components/RopeComponent.h>

/**
 * @file RopeHandles.h
 * @brief What an editor draws and drags to move the pins of a rope, through the 3D camera of its scene (`Physics/CLAUDE.md`, "Editor handles")
 */

namespace BECore {

    struct RopeHandle {
        RopeEnd end = RopeEnd::Start;
        Vec2 position;  // in scene units, where the camera shows the point the pin holds
    };

    inline constexpr size_t kMaxRopeHandles = 2;

    /**
     * @brief The handles of the pinned ends of @p component, whose node is in a tree
     *
     * None for a free end, a pin that names nothing and a point nearer or farther than the camera draws; none at all without a 3D camera, before the
     * first draw of the scene and in a scene that the 2D world simulates. Nothing is logged. @p pathBuffer is scratch for the paths of the pins: a
     * caller that keeps it allocates nothing.
     */
    [[nodiscard]] FixedVector<RopeHandle, kMaxRopeHandles> FindRopeHandles(const RopeComponent& component, String& pathBuffer);

    /**
     * @brief The `offset` of the pin of @p end that puts the point it holds under @p point (scene units)
     *
     * The held point stays in the plane that faces the camera through the point that @p from, the offset at the start of the drag, holds. Empty where
     * that has no handle, and for a @p point that is not a number.
     */
    [[nodiscard]] Optional<Vec3> DragRopeHandle(const RopeComponent& component, RopeEnd end, const Vec3& from, Vec2 point, String& pathBuffer);

}  // namespace BECore
