#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/Memory/Pooled.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>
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
        bool WantsInspectorWrites() const override {
            return true;
        }
        bool HasOnDraw() const override {
            return false;
        }

        [[nodiscard]] RigidBodyType GetBodyType() const {
            return _bodyType;
        }
        [[nodiscard]] float GetLinearDamping() const {
            return _linearDamping;
        }
        [[nodiscard]] float GetAngularDamping() const {
            return _angularDamping;
        }
        [[nodiscard]] float GetGravityScale() const {
            return _gravityScale;
        }
        [[nodiscard]] bool IsRotationFixed() const {
            return _fixedRotation;
        }
        /// True for a fast body that must not pass through other moving ones
        [[nodiscard]] bool IsBullet() const {
            return _bullet;
        }
        [[nodiscard]] bool IsSleepAllowed() const {
            return _sleepAllowed;
        }
        /// Writes the field and the body; switching it off wakes a sleeping one
        void SetSleepAllowed(bool allowed);

        /// The velocity of the body now; the field while there is no body or it is switched off, and a body switched on starts with it
        [[nodiscard]] Vec3 GetLinearVelocity() const;
        /// Writes the field and the body
        void SetLinearVelocity(const Vec3& velocity);
        [[nodiscard]] Vec3 GetAngularVelocity() const;
        void SetAngularVelocity(const Vec3& velocity);

        /// False without a body, and for one that sleeps
        [[nodiscard]] bool IsAwake() const;

        [[nodiscard]] RigidBodySettings GetSettings() const {
            return {_bodyType, _linearVelocity, _angularVelocity, _linearDamping, _angularDamping, _gravityScale, _fixedRotation, _bullet, _sleepAllowed};
        }

    protected:
        void OnEnabledChanged() override;

    private:
        template <typename Record, bool kIn3D>
        friend class PhysicsRecords;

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
    };

}  // namespace BECore
