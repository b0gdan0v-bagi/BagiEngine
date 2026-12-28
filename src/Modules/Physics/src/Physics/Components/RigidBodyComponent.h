#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/Memory/Pooled.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <Physics/PhysicsVec3.h>
#include <cstdint>

namespace BECore {

    class PhysicsWorld2D;
    class PhysicsWorld3D;

    /// Static stays where it is put, Kinematic moves by its velocity and nothing pushes it, Dynamic is moved by forces and contacts
    CORE_ENUM(RigidBodyType, uint8_t, Static, Kinematic, Dynamic)

    /// The fields of a RigidBodyComponent as they are written, which for the velocities is not what a body of a live world has reached
    struct RigidBodySettings {
        RigidBodyType bodyType = RigidBodyType::Dynamic;
        Vec3 linearVelocity;
        Vec3 angularVelocity;
        float linearDamping = 0.0f;
        float angularDamping = 0.0f;
        float gravityScale = 1.0f;
        bool fixedRotation = false;
        bool bullet = false;
        bool sleepAllowed = true;
    };

    /// What was pushed at the centre of mass of a body since the last step, in scene units of length
    struct RigidBodyPushes {
        Vec3 force;    // kg unit/s^2
        Vec3 impulse;  // kg unit/s
        Vec3 torque;   // kg unit^2/s^2
    };

    /**
     * @brief Makes its node a body of the physics world of the scene (PhysicsWorld2DComponent); the colliders of the node, and of those below it
     * down to the next body, are its shapes
     *
     * The origin of the body is the pivot of the node's box (the position without a RectComponent); in a 3D world (PhysicsWorld3DComponent) it is the
     * position of the node, and the box only sizes shapes. The step of the world writes where a dynamic
     * or kinematic body went into the TransformComponent, without which no body is made; nor is one made below a scale that is not even and
     * positive, nor a dynamic one below a body that is not static. A write of the transform or of the box from outside teleports the body; a
     * kinematic body whose parents alone moved is driven after them. The flag of IComponent::IsEnabled() takes the body out of the simulation.
     * Velocities are in scene units per second, the angular one in radians per second; a 2D world reads x and y of the first and z of the second,
     * a 3D one all three components of both. A 3D world makes the Jolt body once the node has a collider with a shape, takes it out of the simulation
     * while the component is disabled, and gives a body whose shapes have no density (`density` 0) a mass of 1 kg and no gravity.
     *
     * The velocity fields are what was written last; what a body has reached is read by the velocity getters. AddForce(), AddImpulse() and AddTorque()
     * push at the centre of mass of a dynamic body: they wait in the component for the next step of the world, a 2D one reading x and y of a force
     * and of an impulse and z of a torque (`Physics/CLAUDE.md`, "A step").
     */
    class RigidBodyComponent : public IComponent {
        BE_CLASS(RigidBodyComponent, ICON = weight, CATEGORY = physics)
    public:
        BE_POOLED_SINGLE_THREAD(RigidBodyComponent)

        RigidBodyComponent() = default;
        ~RigidBodyComponent() override = default;

        void OnAttached() override;
        void OnDetached() override;
        void OnPropertyWritten(StringView field) override;
        void ReportProblems(const SceneNode& node, ComponentProblems& problems) const override;
        /// `{angularVelocity, awake, linearVelocity}` while there is a body that is switched on
        void WriteLiveMember(JsonWriter& writer) const override;
        bool WantsInspectorWrites() const override {
            return true;
        }
        /// In a 3D scene: a body there is a place in the world, so an origin shift moves its node whatever box is on it
        bool IsSpatial() const override;
        bool HasOnDraw() const override {
            return false;
        }

        BE_CPP_ONLY("a script reads the field bodyType") [[nodiscard]] RigidBodyType GetBodyType() const {
            return _bodyType;
        }
        BE_CPP_ONLY("a script reads the field linearDamping") [[nodiscard]] float GetLinearDamping() const {
            return _linearDamping;
        }
        BE_CPP_ONLY("a script reads the field angularDamping") [[nodiscard]] float GetAngularDamping() const {
            return _angularDamping;
        }
        BE_CPP_ONLY("a script reads the field gravityScale") [[nodiscard]] float GetGravityScale() const {
            return _gravityScale;
        }
        BE_CPP_ONLY("a script reads the field fixedRotation") [[nodiscard]] bool IsRotationFixed() const {
            return _fixedRotation;
        }
        /// True for a fast body that must not pass through other moving ones
        BE_CPP_ONLY("a script reads the field bullet") [[nodiscard]] bool IsBullet() const {
            return _bullet;
        }
        BE_CPP_ONLY("a script reads the field sleepAllowed") [[nodiscard]] bool IsSleepAllowed() const {
            return _sleepAllowed;
        }
        /// Writes the field and the body; switching it off wakes a sleeping one
        BE_CPP_ONLY("a script writes the field sleepAllowed") void SetSleepAllowed(bool allowed);

        void SaveRunState(ISerializer& serializer, RunStateNotes& notes) override;
        bool ReadRunState(IDeserializer& deserializer) override;
        void ApplyRunState(const IComponent& dumped) override;

        /// The velocity of the body now; the field while there is no body or it is switched off, and a body switched on starts with it. A velocity that a
        /// load of a state dump left for a body not made yet comes before the field
        BE_FUNCTION [[nodiscard]] Vec3 GetLinearVelocity() const;
        /// Writes the field and the body
        BE_FUNCTION void SetLinearVelocity(const Vec3& velocity);
        BE_FUNCTION [[nodiscard]] Vec3 GetAngularVelocity() const;
        BE_FUNCTION void SetAngularVelocity(const Vec3& velocity);

        /// False without a body, and for one that sleeps
        BE_FUNCTION [[nodiscard]] bool IsAwake() const;

        /// Acts for the next step alone, and is dropped while the physics is paused or no world component of the scene steps the body
        BE_FUNCTION void AddForce(const Vec3& force);
        /// Changes the velocity at the next step; one given while the physics is paused waits for it
        BE_FUNCTION void AddImpulse(const Vec3& impulse);
        /// As AddForce(), about the axes through the centre of mass
        BE_FUNCTION void AddTorque(const Vec3& torque);

        /// What waits for a step, which the call forgets; for the step of the running world
        BE_CPP_ONLY("engine: the step of the physics world takes them") [[nodiscard]] Optional<RigidBodyPushes> TakePushes() {
            Optional<RigidBodyPushes> pushes = _pushes;
            _pushes.reset();
            return pushes;
        }

        BE_CPP_ONLY("engine: the physics worlds make and update the body") [[nodiscard]] RigidBodySettings GetSettings() const {
            return {_bodyType, _linearVelocity, _angularVelocity, _linearDamping, _angularDamping, _gravityScale, _fixedRotation, _bullet, _sleepAllowed};
        }

        // What a load of a state dump left for the body. A world gives it to the body once and drops it; a write of the velocity or a switch off
        // drops it too

        /// What a body is made of: GetSettings() with the velocities that were left in place of the fields
        BE_CPP_ONLY("engine: the physics worlds make the body from them") [[nodiscard]] RigidBodySettings GetStartSettings() const;
        BE_CPP_ONLY("engine: the physics worlds give a loaded velocity to the body") [[nodiscard]] Optional<Vec3> GetHeldLinearVelocity() const {
            return _heldLinear ? Optional<Vec3>(_heldLinear->velocity) : Optional<Vec3>();
        }
        BE_CPP_ONLY("engine: the physics worlds give a loaded velocity to the body") [[nodiscard]] Optional<Vec3> GetHeldAngularVelocity() const {
            return _heldAngular ? Optional<Vec3>(_heldAngular->velocity) : Optional<Vec3>();
        }
        BE_CPP_ONLY("engine: the physics worlds drop them once given") void DropHeldVelocities() {
            _heldLinear.reset();
            _heldAngular.reset();
        }

    protected:
        void OnEnabledChanged() override;

    private:
        struct HeldVelocity {
            Vec3 velocity;
            Vec3 field;  ///< as it was when the velocity was left: a write that names no field drops the velocity only where the field moved
        };

        /// Of the live body, else the one left for it
        [[nodiscard]] Optional<Vec3> FindReachedLinearVelocity() const;
        [[nodiscard]] Optional<Vec3> FindReachedAngularVelocity() const;

        template <typename Record, bool kIn3D>
        friend class PhysicsRecords;

        /// Empty while there is no body or it is switched off
        [[nodiscard]] Optional<Vec3> FindLiveLinearVelocity() const;
        [[nodiscard]] Optional<Vec3> FindLiveAngularVelocity() const;

        /// Whether a force or a torque given now is for a step that comes
        [[nodiscard]] bool TakesForces() const;

        /// Adds @p value to the @p part of the waiting pushes; @p what names it in the log
        void Push(Vec3 RigidBodyPushes::* part, const Vec3& value, StringView what);

        BE_REFLECT_FIELD RigidBodyType _bodyType = RigidBodyType::Dynamic;
        BE_REFLECT_FIELD PhysicsVec3 _linearVelocity;
        BE_REFLECT_FIELD PhysicsVec3 _angularVelocity;
        BE_REFLECT_FIELD float _linearDamping = 0.0f;
        BE_REFLECT_FIELD float _angularDamping = 0.0f;
        BE_REFLECT_FIELD float _gravityScale = 1.0f;
        BE_REFLECT_FIELD bool _fixedRotation = false;
        BE_REFLECT_FIELD bool _bullet = false;
        BE_REFLECT_FIELD bool _sleepAllowed = true;
        // Registered with the 2D and the 3D system of its scene alike: the one whose world component the scene has runs
        PhysicsWorld2D* _world = nullptr;
        PhysicsWorld3D* _world3D = nullptr;
        uint32_t _physicsRecord = 0;    // its record in _world
        uint32_t _physicsRecord3D = 0;  // and in _world3D
        Optional<RigidBodyPushes> _pushes;
        bool _pushRefused = false;  // a push that is no number was logged
        // A detached component of a state dump keeps here what it read
        Optional<HeldVelocity> _heldLinear;
        Optional<HeldVelocity> _heldAngular;
    };

}  // namespace BECore
