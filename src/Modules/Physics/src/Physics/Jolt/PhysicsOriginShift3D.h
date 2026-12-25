#pragma once

#include <BECore/Math/Vec3.h>

/**
 * @file PhysicsOriginShift3D.h
 * @brief What an origin shift moves of a built 3D world (`Scene/Origin/CLAUDE.md`)
 */

namespace BECore {

    struct PhysicsWorld3DState;

    /// Ahead of the move of the transforms (SceneSystem::BeforeOriginShift): notes whose node says what the world last took from it or wrote into it
    void NotePhysicsOriginShift3D(PhysicsWorld3DState& state);

    /// Once the transforms moved: moves what the world keeps in scene positions, so that only a write that was pending before shows as one
    void ShiftPhysicsOrigin3D(PhysicsWorld3DState& state, const Vec3& offset);

}  // namespace BECore
