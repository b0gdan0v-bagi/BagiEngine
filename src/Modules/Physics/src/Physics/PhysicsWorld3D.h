#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TypedRef.h>
#include <BECore/Scene/SceneSystem.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/PassKey.h>
#include <Events/ModelEvents.h>
#include <Events/SceneEvents.h>
#include <Events/SubscriptionHolder.h>
#include <Physics/Components/CharacterControllerComponent.h>
#include <Physics/Components/RopeComponent.h>
#include <Physics/PhysicsContacts.h>
#include <Physics/PhysicsPath3D.h>
#include <Physics/PhysicsQueries3D.h>
#include <cstdint>
#include <expected>

namespace BECore {

    class ColliderComponent;
    class IRenderer;
    class JointComponent;
    class PhysicsWorld2D;
    class PhysicsWorld3DComponent;
    class RigidBodyComponent;
    class Scene;
    struct PhysicsWorld3DState;

    /**
     * @brief The 3D physics of one scene: from the first step until the world component leaves, the Jolt world made of its components
     * (`Physics/Jolt/CLAUDE.md`)
     *
     * A physics component makes it as it is attached, as it does the PhysicsWorld2D, so the order of the nodes of a scene does not matter. It steps for
     * the first PhysicsWorld3DComponent of the scene; without one nothing is simulated, and a scene that has a PhysicsWorld2DComponent is simulated in 2D
     * only.
     *
     * Scripts get it by the name of the type and call its queries and FindPath(), the methods marked for them, and nothing else.
     */
    class PhysicsWorld3D : public SceneSystem, public SubscriptionHolder {
        BE_CLASS(PhysicsWorld3D)

    public:
        explicit PhysicsWorld3D(Scene& scene);
        ~PhysicsWorld3D() override;

        TypedRef GetScriptObject() override {
            return TypedRef::Of(*this);
        }

        /// The wireframes of `PhysicsDebugDraw`, while it is on, over a scene that this world simulates
        void DrawOverlay(IRenderer& renderer) override;

        /// The bodies of a built world move with their nodes, asleep or awake, and what it keeps of contacts with them (`Scene/Origin/CLAUDE.md`)
        void BeforeOriginShift(const OriginShift& shift) override;
        void OnOriginShift(const OriginShift& shift) override;

        /// Every collider, for a pick of the scene, when the scene is simulated in 3D
        void VisitPickShapes(FunctionRef<void(const IComponent&)> visit) override;
        /// The shape of a collider where its node is now (`Jolt/Query/CLAUDE.md`, "Pick")
        Optional<ScenePickShape> FindPickShape(const IComponent& component, const Ray3& ray, float reach) override;

        /// True while there is a Jolt world
        [[nodiscard]] bool IsBuilt() const;

        /// True while a component steps this world: the first one there is enabled. Nothing about a 2D world, which takes the scene from it
        [[nodiscard]] bool WillStep() const;

        /// The pairs of solid shapes in touch, those of a body that has left since the last step not among them
        [[nodiscard]] size_t CountTouchingPairs();

        /// The nearest collider on the segment from @p from to @p to, both in scene units (`Jolt/Query/CLAUDE.md`)
        BE_FUNCTION [[nodiscard]] Optional<PhysicsQueryHit> RayCast(const Vec3& from, const Vec3& to, const Optional<PhysicsQueryFilter>& filter = {}) const;
        /// Every collider on that segment, nearest first, into @p out, which is emptied and keeps its storage
        BE_FUNCTION void RayCastAll(const Vec3& from, const Vec3& to, const Optional<PhysicsQueryFilter>& filter, Vector<PhysicsQueryHit>& out) const;

        /// The first collider that @p shape meets as its centre goes from @p from to @p to
        BE_FUNCTION [[nodiscard]] Optional<PhysicsQueryHit> ShapeCast(const PhysicsQueryShape& shape, const Vec3& from, const Vec3& to, const Optional<PhysicsQueryFilter>& filter = {}) const;
        /// Every collider that @p shape touches with its centre at @p center, into @p out as RayCastAll() fills it
        BE_FUNCTION void Overlap(const PhysicsQueryShape& shape, const Vec3& center, const Optional<PhysicsQueryFilter>& filter, Vector<PhysicsQueryHit>& out) const;

        /// A way on foot from the ground under @p from to within reach of @p to, around what is solid and static, into @p out as points at foot height; empty
        /// when there is none (`Jolt/Navigation/CLAUDE.md`)
        BE_FUNCTION void FindPath(const Vec3& from, const Vec3& to, const Optional<PhysicsPathOptions>& options, Vector<Vec3>& out) const;

        /// The contacts of one kind that the last step saw, valid until the next step or until the world is dropped, which empties them
        [[nodiscard]] Span<const PhysicsContact> GetContacts(PhysicsContactKind kind) const;

        /// How many steps were simulated; it never goes back
        [[nodiscard]] uint64_t GetStepCount() const;

        /// The threads each world built from now on asks for in place of the setting `physicsThreads`; 0 gives the setting back
        void SetThreadCount(uint32_t threads);
        /// The threads the built world steps with, which may be fewer than were asked for; 0 while there is no world
        [[nodiscard]] uint32_t GetThreadCount() const;

        /// How many shapes of hulls and meshes were cooked from their models since the system was made: what a spawn of model colliders costs the main thread
        [[nodiscard]] uint32_t GetModelCookCount() const;

        /// For the module and its tests: the type is in Physics/Jolt/
        [[nodiscard]] const PhysicsWorld3DState& GetState() const;

        void AddWorld(PhysicsWorld3DComponent& component, PassKey<PhysicsWorld3DComponent>);
        void RemoveWorld(PhysicsWorld3DComponent& component, PassKey<PhysicsWorld3DComponent>);
        /// After a field of @p component was written: the world is dropped when a value that is built into it changed, else it takes the rest as it is
        void ApplySettings(const PhysicsWorld3DComponent& component, PassKey<PhysicsWorld3DComponent>);
        /// False when nothing was stepped: @p component is not the running one, or the scene is simulated in 2D
        bool Step(const PhysicsWorld3DComponent& component, float deltaTime, PassKey<PhysicsWorld3DComponent>);

        void AddBody(RigidBodyComponent& component, PassKey<RigidBodyComponent>);
        void RemoveBody(RigidBodyComponent& component, PassKey<RigidBodyComponent>);
        /// After the body was switched on or off: it leaves the simulation, or comes back with the velocities of its fields
        void ApplyEnabled(const RigidBodyComponent& component, PassKey<RigidBodyComponent>);
        /// After the field was written through its setter: the live body takes it
        void ApplyLinearVelocity(const RigidBodyComponent& component, PassKey<RigidBodyComponent>);
        void ApplyAngularVelocity(const RigidBodyComponent& component, PassKey<RigidBodyComponent>);
        /// Gives a body that exists and is switched on the velocities a load left in the component
        void ApplyHeldVelocities(const RigidBodyComponent& component, PassKey<RigidBodyComponent>);
        /// After a field of the body was written, @p field its name, empty when the writer does not say which
        void ApplyField(const RigidBodyComponent& component, StringView field, PassKey<RigidBodyComponent>);
        /// In scene units per second; empty while the component has no Jolt body that is switched on
        [[nodiscard]] Optional<Vec3> FindLinearVelocity(const RigidBodyComponent& component, PassKey<RigidBodyComponent>) const;
        [[nodiscard]] Optional<Vec3> FindAngularVelocity(const RigidBodyComponent& component, PassKey<RigidBodyComponent>) const;
        [[nodiscard]] bool IsAwake(const RigidBodyComponent& component, PassKey<RigidBodyComponent>) const;

        void AddCollider(ColliderComponent& component, PassKey<ColliderComponent>);
        void RemoveCollider(ColliderComponent& component, PassKey<ColliderComponent>);
        /// After a field of the collider was written from outside: its shape is made anew at the next step
        void ApplyChange(const ColliderComponent& component, PassKey<ColliderComponent>);

        void AddCharacter(CharacterControllerComponent& component, PassKey<CharacterControllerComponent>);
        void RemoveCharacter(CharacterControllerComponent& component, PassKey<CharacterControllerComponent>);
        /// After the character was switched on or off: off, it is gone at once, and the next step makes it again
        void ApplyEnabled(const CharacterControllerComponent& component, PassKey<CharacterControllerComponent>);
        /// After a field of the character was written: the next step takes it
        void ApplyChange(const CharacterControllerComponent& component, PassKey<CharacterControllerComponent>);
        void Jump(const CharacterControllerComponent& component, float speed, PassKey<CharacterControllerComponent>);
        [[nodiscard]] std::expected<CharacterWalkProgress, CharacterWalkRefusal> StartWalk(const CharacterControllerComponent& component, const Vec3& point, const CharacterWalkOptions& options,
                                                                                           PassKey<CharacterControllerComponent>);
        void StopWalk(const CharacterControllerComponent& component, PassKey<CharacterControllerComponent>);
        [[nodiscard]] Optional<CharacterWalkProgress> FindWalk(const CharacterControllerComponent& component, PassKey<CharacterControllerComponent>) const;
        /// Gives a character that exists what a load left in the component
        void ApplyHeldMotion(const CharacterControllerComponent& component, PassKey<CharacterControllerComponent>);
        /// What the character carries into its next step; empty while there is no character
        [[nodiscard]] Optional<CharacterMotion> FindMotion(const CharacterControllerComponent& component, PassKey<CharacterControllerComponent>) const;
        /// The four below answer for a component with no character as for one in the air that does not move
        [[nodiscard]] Vec3 FindVelocity(const CharacterControllerComponent& component, PassKey<CharacterControllerComponent>) const;
        [[nodiscard]] CharacterGroundState FindGroundState(const CharacterControllerComponent& component, PassKey<CharacterControllerComponent>) const;
        [[nodiscard]] Vec3 FindGroundNormal(const CharacterControllerComponent& component, PassKey<CharacterControllerComponent>) const;
        [[nodiscard]] SceneNode* FindGroundNode(const CharacterControllerComponent& component, PassKey<CharacterControllerComponent>) const;
        /// For a scene that is simulated in 2D, which makes no character: an error for each that has not had one
        void ReportCharactersIn2D(PassKey<PhysicsWorld2D>);

        void AddRope(RopeComponent& component, PassKey<RopeComponent>);
        void RemoveRope(RopeComponent& component, PassKey<RopeComponent>);
        /// After the rope was switched on or off: off, it is gone at once, and the next step lays it again
        void ApplyEnabled(const RopeComponent& component, PassKey<RopeComponent>);
        /// After a field of the rope was written: the next step takes it
        void ApplyChange(const RopeComponent& component, PassKey<RopeComponent>);
        /// After the pin of @p end was written with a blend of its own, which the next step takes it with
        void SwitchPin(const RopeComponent& component, RopeEnd end, float blendSeconds, PassKey<RopeComponent>);
        /// The particles of the rope in scene units, empty while it has none
        [[nodiscard]] Span<const Vec3> FindParticles(const RopeComponent& component, PassKey<RopeComponent>) const;
        /// For a scene that is simulated in 2D, which lays no rope: an error for each that has not had one
        void ReportRopesIn2D(PassKey<PhysicsWorld2D>);

        void AddJoint(JointComponent& component, PassKey<JointComponent>);
        void RemoveJoint(JointComponent& component, PassKey<JointComponent>);
        /// After a field of the joint was written, @p field its name, empty when the writer does not say which
        void ApplyChange(const JointComponent& component, StringView field, PassKey<JointComponent>);

    private:
        /// Makes the Jolt world with the settings of @p settings
        void Build(const PhysicsWorld3DComponent& settings);
        /// Destroys the Jolt world; the components stay registered
        void Drop();
        /// The shapes of the colliders of the reloaded model are made anew: a step and a preview compare the path, which a new file keeps
        void OnModelReloaded(const ModelEvents::ModelReloadedEvent& event);
        /// The joints that ropes drive are written here: the global event of a frame comes after every animator of the scene
        void OnSceneUpdate(const SceneEvents::SceneUpdateEvent& event);
        /// True when the scene has a 2D world component, which wins; logs that once while it is so
        bool IsRunIn2D();
        void SortRecordsByTree();
        /// Reads again who owns each collider, which bodies each joint names and what stands above each body, after a change of the components or a move of a node
        void ReadStructure();

        Scene& _scene;
        UniquePtr<PhysicsWorld3DState> _state;
    };

}  // namespace BECore
