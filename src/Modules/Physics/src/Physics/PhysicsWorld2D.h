#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/Scene/SceneSystem.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/PassKey.h>
#include <cstdint>

namespace BECore {

    class ColliderComponent;
    class PhysicsWorld2DComponent;
    class RigidBodyComponent;
    class Scene;
    class SceneNode;
    struct PhysicsBodyRecord;
    struct PhysicsColliderRecord;
    struct PhysicsWorld2DState;

    /**
     * @brief The 2D physics of one scene: the registry of its bodies and colliders and, from the first step until the world component leaves, the
     * Box2D world made of them (`Physics/CLAUDE.md`)
     *
     * A physics component makes it as it is attached. It steps for the first PhysicsWorld2DComponent of the scene; without one nothing is simulated.
     */
    class PhysicsWorld2D final : public SceneSystem {
    public:
        explicit PhysicsWorld2D(Scene& scene);
        ~PhysicsWorld2D() override;

        /// True while there is a Box2D world
        [[nodiscard]] bool IsBuilt() const;

        /// The threads each world built from now on asks for in place of the setting `physicsThreads`; 0 gives the setting back
        void SetThreadCount(uint32_t threads);

        /// For the module and its tests: the type is in Physics/Internal/
        [[nodiscard]] const PhysicsWorld2DState& GetState() const;

        void AddWorld(PhysicsWorld2DComponent& component, PassKey<PhysicsWorld2DComponent>);
        void RemoveWorld(PhysicsWorld2DComponent& component, PassKey<PhysicsWorld2DComponent>);
        void ApplySettings(const PhysicsWorld2DComponent& component, PassKey<PhysicsWorld2DComponent>);
        void Step(const PhysicsWorld2DComponent& component, float deltaTime, PassKey<PhysicsWorld2DComponent>);

        void AddBody(RigidBodyComponent& component, PassKey<RigidBodyComponent>);
        void RemoveBody(RigidBodyComponent& component, PassKey<RigidBodyComponent>);
        void ApplyEnabled(const RigidBodyComponent& component, PassKey<RigidBodyComponent>);
        void ApplyLinearVelocity(const RigidBodyComponent& component, const Vec3& velocity, PassKey<RigidBodyComponent>);
        void ApplyAngularVelocity(const RigidBodyComponent& component, const Vec3& velocity, PassKey<RigidBodyComponent>);
        /// Empty while the component has no Box2D body that is switched on
        [[nodiscard]] Optional<Vec3> FindLinearVelocity(const RigidBodyComponent& component, PassKey<RigidBodyComponent>) const;
        [[nodiscard]] Optional<Vec3> FindAngularVelocity(const RigidBodyComponent& component, PassKey<RigidBodyComponent>) const;
        [[nodiscard]] bool IsAwake(const RigidBodyComponent& component, PassKey<RigidBodyComponent>) const;

        void AddCollider(ColliderComponent& component, PassKey<ColliderComponent>);
        void RemoveCollider(ColliderComponent& component, PassKey<ColliderComponent>);

    private:
        /// Makes the Box2D world with the settings of @p settings; false when Box2D has no place for one more
        bool Build(const PhysicsWorld2DComponent& settings);
        /// Destroys the Box2D world; the components stay registered
        void Drop();
        void SortRecordsByTree();
        /// Brings the Box2D bodies and shapes up to what the registered components are now
        void ApplyChanges();
        void CreateBody(PhysicsBodyRecord& record);
        void CreateShape(PhysicsColliderRecord& record);
        void WriteBack();

        Scene& _scene;
        UniquePtr<PhysicsWorld2DState> _state;
    };

}  // namespace BECore
