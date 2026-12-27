#pragma once

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Math/Vec3.h>
// clang-format on
#include <BECore/Math/Vec3.h>
#include <BECore/Types/Types.h>
#include <Physics/Components/CharacterControllerComponent.h>
#include <cstdint>
#include <expected>

/**
 * @file PhysicsWalk3D.h
 * @brief A character that walks a path to a point (`Physics/Jolt/Character/CLAUDE.md`, "Walk")
 */

namespace BECore {

    struct PhysicsCharacterRecord3D;
    struct PhysicsWorld3DState;

    struct PhysicsCharacterWalk3D {
        CharacterWalkState state = CharacterWalkState::Idle;
        uint32_t serial = 0;       // of the walk, from PhysicsWorld3DState::lastWalkSerial
        Vector<Vec3> path;         // in scene units, from where it was found to within reach of the target
        size_t next = 0;           // the point of the path that is walked to
        Vec3 target;               // in scene units
        float speed = 0.0f;        // in metres a second
        float reach = 0.0f;        // in metres
        float left = 0.0f;         // of the path, in metres, when the walk last got on
        float idleSeconds = 0.0f;  // of game time since then
        uint32_t replans = 0;      // how often the path was found anew
    };

    /// Finds a path for the character of @p record and walks it from the next step on; on a refusal the walk is Idle
    [[nodiscard]] std::expected<void, CharacterWalkRefusal> StartPhysicsWalk3D(PhysicsWorld3DState& state, PhysicsCharacterRecord3D& record, const Vec3& point, const CharacterWalkOptions& options);

    [[nodiscard]] CharacterWalkProgress MakePhysicsWalkProgress3D(const PhysicsWorld3DState& state, const PhysicsCharacterWalk3D& walk);

    /// Makes the walk Idle; its list keeps its storage
    void StopPhysicsWalk3D(PhysicsCharacterWalk3D& walk);

    /// The horizontal velocity that the walk of a Walking character asks of this step, in metres a second
    [[nodiscard]] JPH::Vec3 FindPhysicsWalkVelocity3D(const PhysicsWorld3DState& state, const PhysicsCharacterRecord3D& record, float deltaTime);

    /// After the character of @p record has moved: the next point, the arrival, and the path anew for one that does not get on
    void AdvancePhysicsWalk3D(PhysicsWorld3DState& state, PhysicsCharacterRecord3D& record, float deltaTime);

    /// Moves the walk with an origin shift of the scene; @p offset is in scene units
    void ShiftPhysicsWalk3D(PhysicsCharacterWalk3D& walk, const Vec3& offset);

}  // namespace BECore
