#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/Scene/SceneSystem.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/PassKey.h>
#include <Physics/PhysicsContacts.h>
#include <cstdint>

namespace BECore {

    class ColliderComponent;
    class IRenderer;
    class JointComponent;
    class PhysicsWorld2DComponent;
    class RigidBodyComponent;
    class Scene;
    class SceneNode;
    struct PhysicsWorld2DState;

    /**
     * @brief The 2D physics of one scene: the registry of its bodies, colliders and joints and, from the first step until the world component leaves, the
     * Box2D world made of them (`Physics/CLAUDE.md`)
     *
     * A physics component makes it as it is attached. It steps for the first PhysicsWorld2DComponent of the scene; without one nothing is simulated.
     */
    class PhysicsWorld2D final : public SceneSystem {
    public:
        explicit PhysicsWorld2D(Scene& scene);
        ~PhysicsWorld2D() override;

        /// The debug draw (PhysicsDebugDraw), nothing while it is off
        void DrawOverlay(IRenderer& renderer) override;

        /// A 2D world does not follow an origin shift: logs an error
        void OnOriginShift(const OriginShift& shift) override;

        /// True while there is a Box2D world
        [[nodiscard]] bool IsBuilt() const;

        /// True while a component steps this world: the first one there is enabled, and the last try to build the world did not fail
        [[nodiscard]] bool WillStep() const;

        /// The contacts of one kind that the last step saw, valid until the next step or until the world is dropped, which empties them
        [[nodiscard]] Span<const PhysicsContact> GetContacts(PhysicsContactKind kind) const;

        /// How many steps were simulated; it never goes back, and tells a reader whether the contacts are new (a paused world keeps them)
        [[nodiscard]] uint64_t GetStepCount() const;

        /// The threads each world built from now on asks for in place of the setting `physicsThreads`; 0 gives the setting back
        void SetThreadCount(uint32_t threads);
        /// The threads the built world steps with, which may be fewer than were asked for; 0 while there is no world
        [[nodiscard]] uint32_t GetThreadCount() const;

        /// For the module and its tests: the type is in Physics/Internal/
        [[nodiscard]] const PhysicsWorld2DState& GetState() const;

        void AddWorld(PhysicsWorld2DComponent& component, PassKey<PhysicsWorld2DComponent>);
        void RemoveWorld(PhysicsWorld2DComponent& component, PassKey<PhysicsWorld2DComponent>);
        void ApplySettings(const PhysicsWorld2DComponent& component, PassKey<PhysicsWorld2DComponent>);
        /// False when nothing was stepped: @p component is not the running one, or Box2D could not build the world
        bool Step(const PhysicsWorld2DComponent& component, float deltaTime, PassKey<PhysicsWorld2DComponent>);

        void AddBody(RigidBodyComponent& component, PassKey<RigidBodyComponent>);
        void RemoveBody(RigidBodyComponent& component, PassKey<RigidBodyComponent>);
        void ApplyEnabled(const RigidBodyComponent& component, PassKey<RigidBodyComponent>);
        void ApplyField(const RigidBodyComponent& component, StringView field, PassKey<RigidBodyComponent>);
        /// After the velocity field was set by code: into the body, when there is one
        void ApplyLinearVelocity(const RigidBodyComponent& component, PassKey<RigidBodyComponent>);
        void ApplyAngularVelocity(const RigidBodyComponent& component, PassKey<RigidBodyComponent>);
        /// Gives a body that exists and is switched on the velocities a load left in the component
        void ApplyHeldVelocities(const RigidBodyComponent& component, PassKey<RigidBodyComponent>);
        /// Empty while the component has no Box2D body that is switched on
        [[nodiscard]] Optional<Vec3> FindLinearVelocity(const RigidBodyComponent& component, PassKey<RigidBodyComponent>) const;
        [[nodiscard]] Optional<Vec3> FindAngularVelocity(const RigidBodyComponent& component, PassKey<RigidBodyComponent>) const;
        [[nodiscard]] bool IsAwake(const RigidBodyComponent& component, PassKey<RigidBodyComponent>) const;

        void AddCollider(ColliderComponent& component, PassKey<ColliderComponent>);
        void RemoveCollider(ColliderComponent& component, PassKey<ColliderComponent>);
        /// After a field of the collider was written from outside: its shape is made anew at the next step
        void ApplyChange(const ColliderComponent& component, PassKey<ColliderComponent>);

        void AddJoint(JointComponent& component, PassKey<JointComponent>);
        void RemoveJoint(JointComponent& component, PassKey<JointComponent>);
        /// After a field of the joint was written, @p field its name, empty when the writer does not say which
        void ApplyChange(const JointComponent& component, StringView field, PassKey<JointComponent>);

    private:
        /// Makes the Box2D world with the settings of @p settings; false when Box2D has no place for one more
        bool Build(const PhysicsWorld2DComponent& settings);
        /// Destroys the Box2D world; the components stay registered
        void Drop();
        void SortRecordsByTree();
        /// Reads again who owns each collider, which bodies each joint names and what stands above each body, after a change of the components or a move of a node
        void ReadStructure();

        Scene& _scene;
        UniquePtr<PhysicsWorld2DState> _state;
    };

}  // namespace BECore
