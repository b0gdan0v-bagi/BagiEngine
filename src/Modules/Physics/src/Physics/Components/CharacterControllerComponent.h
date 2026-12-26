#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Utils/EnumUtils.h>
#include <Physics/PhysicsVec3.h>
#include <cstdint>
#include <expected>

namespace BECore {

    class PhysicsWorld3D;
    class SceneNode;

    /**
     * @brief What a character stands on, as the last step found it
     *
     * OnGround walks and may jump; OnSteepGround is on a slope steeper than `maxSlope` and slides down; NotSupported touches something that does not
     * hold it; InAir touches nothing, which is also the answer while there is no character.
     */
    CORE_ENUM(CharacterGroundState, uint8_t, OnGround, OnSteepGround, NotSupported, InAir)

    /// Of the walk to a point: Idle before one and after StopWalk(), Arrived within its reach, Stuck when it could not get on
    CORE_ENUM(CharacterWalkState, uint8_t, Idle, Walking, Arrived, Stuck)

    /// How WalkTo() walks; a script gives it as a table, whose keys are the field names
    struct CharacterWalkOptions {
        BE_CLASS(CharacterWalkOptions)

        BE_REFLECT_FIELD float speed = 0.0f;  // in scene units a second; 0 is 4 m/s
        BE_REFLECT_FIELD float reach = 0.0f;  // how near the target the walk ends, horizontally; 0 is the radius and half a metre
    };

    /// Why no walk was begun
    CORE_ENUM(CharacterWalkRefusalReason, uint8_t, NoCharacter, BadOptions, NoPath)

    struct CharacterWalkRefusal {
        CharacterWalkRefusalReason reason = CharacterWalkRefusalReason::NoCharacter;
        /// Of NoPath: how near the target the search came, in scene units; empty when there was no search (no ground under the walker, a point too far)
        Optional<float> nearest;
    };

    /// A walk as the engine code that waits for it follows it
    struct CharacterWalkProgress {
        CharacterWalkState state = CharacterWalkState::Idle;
        uint32_t serial = 0;  // every walk that a world begins has another one, so a walk that replaced it shows
        float reach = 0.0f;   // of the walk, in scene units
        Vec3 target;          // where it leads, in scene units; an origin shift of the scene moves it
    };

    /// The fields of a CharacterControllerComponent as they are written
    struct CharacterSettings {
        Vec3 moveVelocity;
        float maxSlope = 50.0f;
        float stepHeight = 0.4f;
        float gravityScale = 1.0f;
        float mass = 70.0f;
        float maxPushForce = 100.0f;
    };

    /// What a character carries from one step into the next beside its place
    struct CharacterMotion {
        Vec3 velocity;           ///< scene units per second
        float jumpSpeed = 0.0f;  ///< of a Jump() not stepped yet, 0 for none
    };

    /**
     * @brief Makes its node a character of the 3D physics world of the scene: a shape that the game walks, which stops at what is solid, climbs
     * slopes and steps and pushes dynamic bodies, and which no force turns or throws (`Physics/Jolt/Character/CLAUDE.md`)
     *
     * It takes the place of a RigidBodyComponent, and a node holds one: a further one is refused. Its shape, offset, layer and mask are those of the
     * first enabled collider of its own node that is no sensor: a sphere, box, capsule or convex hull. The place of the character is the position
     * of its node, which the step writes; its turn is the rotation of the node, which the step only reads. +Y is up. A write of the transform from
     * outside teleports it. The flag of IComponent::IsEnabled() takes the character out of the world.
     *
     * `moveVelocity` is what the character walks with, in scene units per second; its y is not used. While it walks to a point (WalkTo()) the walk's
     * velocity takes its place, and the field is left as it is. `maxSlope` is in degrees, `stepHeight` in scene
     * units (how high it walks up, and how far it sticks to the floor going down), `mass` in kg (what it weighs on what it stands on) and
     * `maxPushForce` in N.
     */
    class CharacterControllerComponent : public IComponent {
        BE_CLASS(CharacterControllerComponent, ICON = footprints, CATEGORY = physics)
    public:
        CharacterControllerComponent() = default;
        ~CharacterControllerComponent() override = default;

        void OnAttached() override;
        void OnDetached() override;
        void OnPropertyWritten(StringView field) override;
        void ReportProblems(const SceneNode& node, ComponentProblems& problems) const override;
        bool WantsInspectorWrites() const override {
            return true;
        }
        bool HasOnDraw() const override {
            return false;
        }

        void SaveRunState(ISerializer& serializer, RunStateNotes& notes) override;
        bool ReadRunState(IDeserializer& deserializer) override;
        void ApplyRunState(const IComponent& dumped) override;

        BE_CPP_ONLY("a script reads the field moveVelocity") [[nodiscard]] Vec3 GetMoveVelocity() const {
            return _moveVelocity;
        }
        /// Kept until it is written again; the next step walks with it
        BE_CPP_ONLY("a script writes the field moveVelocity") void SetMoveVelocity(const Vec3& velocity);
        /// The next step throws the character up at @p speed, in scene units per second, if it stands on ground then; else the call does nothing
        BE_FUNCTION void Jump(float speed);

        /// Walks on foot to @p point around what is solid and static, from the next step on (`Jolt/Character/CLAUDE.md`, "Walk"). False, with the walk
        /// Idle, before the character is made (at the first step), when there is no path and for options that cannot be used
        BE_FUNCTION bool WalkTo(const Vec3& point, const Optional<CharacterWalkOptions>& options = {});
        /// Ends the walk: `moveVelocity` walks the character again
        BE_FUNCTION void StopWalk();
        BE_FUNCTION [[nodiscard]] CharacterWalkState GetWalkState() const;
        /// WalkTo() that says why there is no walk
        BE_CPP_ONLY("engine: the control method walk_to; a script calls WalkTo")
        [[nodiscard]] std::expected<CharacterWalkProgress, CharacterWalkRefusal> StartWalk(const Vec3& point, const CharacterWalkOptions& options);
        /// Empty while there is no character
        BE_CPP_ONLY("engine: the control method walk_to; a script calls GetWalkState") [[nodiscard]] Optional<CharacterWalkProgress> FindWalk() const;

        /// How fast the last step moved the character, in scene units per second: zero against a wall whatever the move velocity says
        BE_FUNCTION [[nodiscard]] Vec3 GetVelocity() const;
        BE_FUNCTION [[nodiscard]] CharacterGroundState GetGroundState() const;
        /// The normal of what it stands on or touches, zero in the air
        BE_FUNCTION [[nodiscard]] Vec3 GetGroundNormal() const;
        /// The node of the collider it stands on or touches, null in the air; valid until the next step
        BE_FUNCTION [[nodiscard]] SceneNode* GetGroundNode() const;

        BE_CPP_ONLY("engine: the 3D physics world builds the character from them") [[nodiscard]] CharacterSettings GetSettings() const {
            return {_moveVelocity, _maxSlope, _stepHeight, _gravityScale, _mass, _maxPushForce};
        }

        /// What a load of a state dump left for a character that is not made yet; the world that makes it takes it once, and a switch off drops it
        BE_CPP_ONLY("engine: the 3D physics world takes what a dump load left") [[nodiscard]] const Optional<CharacterMotion>& GetHeldMotion() const {
            return _heldMotion;
        }
        BE_CPP_ONLY("engine: the 3D physics world drops it once taken") void DropHeldMotion() {
            _heldMotion.reset();
        }

    protected:
        void OnEnabledChanged() override;

    private:
        template <typename Record, bool kIn3D>
        friend class PhysicsRecords;

        BE_REFLECT_FIELD PhysicsVec3 _moveVelocity;
        BE_REFLECT_FIELD float _maxSlope = 50.0f;
        BE_REFLECT_FIELD float _stepHeight = 0.4f;
        BE_REFLECT_FIELD float _gravityScale = 1.0f;
        BE_REFLECT_FIELD float _mass = 70.0f;
        BE_REFLECT_FIELD float _maxPushForce = 100.0f;
        PhysicsWorld3D* _world3D = nullptr;
        uint32_t _physicsRecord3D = 0;  // its record in _world3D
        // A detached component of a state dump keeps here what it read
        Optional<CharacterMotion> _heldMotion;
    };

}  // namespace BECore
