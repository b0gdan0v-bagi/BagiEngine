#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/Types/Types.h>
#include <Physics/PhysicsPath3D.h>

/**
 * @file PhysicsPath3DProbe.h
 * @brief A path over a built 3D world: what the search asks, answered by casts (`Physics/Jolt/Navigation/CLAUDE.md`)
 */

namespace BECore {

    struct ColliderTag3D;
    struct PhysicsWorld3DState;

    /// How far past the radius of the walker the reach goes when none is given
    inline constexpr float kPathReachMarginMetres = 0.5f;

    /**
     * @brief PhysicsWorld3D::FindPath() for a walker of the module's own; lengths are in scene units
     * @param walker the tag of the walker's shape, with which only what its layer and mask meet is there; null for no walker
     * @return how near @p to the search came, 0 for a path; empty when there was no search: no built world, a number that cannot be used or no ground
     * under @p from
     */
    Optional<float> FindPhysicsPath3D(PhysicsWorld3DState& state, const Vec3& from, const Vec3& to, const PhysicsPathOptions& options, const ColliderTag3D* walker, Vector<Vec3>& out);

}  // namespace BECore
