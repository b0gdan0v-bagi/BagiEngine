#pragma once

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/BodyID.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
// clang-format on
#include <BECore/Math/Vec3.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Types/Types.h>
#include <Physics/Components/CharacterControllerComponent.h>
#include <Physics/Internal/PhysicsRules.h>
#include <Physics/Jolt/Character/PhysicsWalk3D.h>
#include <Physics/Jolt/PhysicsPose3D.h>

/**
 * @file PhysicsCharacters3D.h
 * @brief The characters of a 3D world: what keeps a node from being one, and their part of a step (`Physics/Jolt/Character/CLAUDE.md`)
 */

namespace BECore {

    class ColliderComponent;
    struct PhysicsWorld3DState;

    struct PhysicsCharacterRecord3D {
        CharacterControllerComponent* component = nullptr;
        ColliderComponent* collider = nullptr;  // whose shape it takes in this step; null while there is no character
        JPH::Ref<JPH::CharacterVirtual> character;
        JPH::ShapeRefC shape;                                             // as `character` was last given it
        PhysicsBodyInputs3D inputs;                                       // of the node, as read by this step
        PhysicsBodyInputs3D seen;                                         // of the node, as last given to `character` or written from it
        PhysicsCharacterValues3D values;                                  // of the fields as last checked
        IntrusivePtr<SceneNode> ground;                                   // the node of the collider under it after the last step
        Vec3 velocity;                                                    // reached by the last step, in scene units per second
        float jumpSpeed = 0.0f;                                           // of a Jump() for the next step, in scene units per second; 0 for none
        PhysicsCharacterWalk3D walk;                                      // while Walking it takes the place of `moveVelocity`
        PhysicsCharacterRefusal refused = PhysicsCharacterRefusal::None;  // why there is no character, and that was logged
        bool stale = true;                                                // fields written since they were checked
        bool noRoom = false;                                              // that the world had no body for it, and that was logged
        bool current = false;                                             // scratch of an origin shift, as PhysicsBodyRecord3D's
    };

    /// What a world finds of a node that holds a CharacterControllerComponent, from the components alone
    struct PhysicsCharacterCheck3D {
        PhysicsCharacterRefusal refusal = PhysicsCharacterRefusal::None;
        ColliderComponent* collider = nullptr;  // of the shape, with no refusal
        PhysicsBodyInputs3D inputs;             // with no refusal
    };

    /// @p controller is a component of @p node; the node's character is that of its first one
    [[nodiscard]] PhysicsCharacterCheck3D CheckCharacter3D(const CharacterControllerComponent& controller, const SceneNode& node, float unitsPerMeter);

    /// For a person, why @p node, or a further controller of it, has no character; @p refusal is not None
    [[nodiscard]] String DescribeCharacterRefusal3D(PhysicsCharacterRefusal refusal, const SceneNode& node);

    /// Refuses or reads each character ahead of the colliders, which take their place from it; destroys what is no character any more
    void SyncPhysicsCharacters3D(PhysicsWorld3DState& state);

    /// After the joints and ahead of the Jolt step: makes, reshapes and moves the characters in their order and writes their positions
    void StepPhysicsCharacters3D(PhysicsWorld3DState& state, float deltaTime);

    /// Gives the character of @p record what a load left in its component, once
    void GiveHeldCharacterMotion3D(const PhysicsWorld3DState& state, PhysicsCharacterRecord3D& record);

    /// Destroys the character of @p record, which needs the system it was made in, and ends the contacts of its body at the next read of them
    void DropPhysicsCharacter3D(PhysicsWorld3DState& state, PhysicsCharacterRecord3D& record);

}  // namespace BECore
