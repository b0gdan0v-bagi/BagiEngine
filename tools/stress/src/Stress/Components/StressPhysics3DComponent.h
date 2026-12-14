#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/PoolString/StaticPoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Stress/BallField3D.h>
#include <Stress/StressSettings.h>
#include <cstddef>
#include <cstdint>

namespace BECore::SceneEvents {
    struct SceneFixedUpdateEvent;
    struct SceneUpdateEvent;
}  // namespace BECore::SceneEvents

namespace BECore::Stress {

    class StressContext;

    /// The fixed steps of the shaken mode before it is the state to measure: the pile has left the places it was laid at
    inline constexpr uint64_t kShaken3DReadySteps = 2 * kShakePeriodSteps3D;
    /// The settled mode is measured once no body is awake, and after so many fixed steps whatever is
    inline constexpr uint64_t kSettled3DReadySteps = 600;
    /// Bodies the world has room for beside the objects: the box and the static body of this node
    inline constexpr uint32_t kBodyMargin3D = 16;

    /**
     * @brief The scene `StressPhysics3D`: `StressState::GetCount()` objects of the shape `--stress-physics-shape` on child nodes of this node, in the
     * box of the sibling node `Box`
     *
     * A change of `StressState::Version()` removes every object and lays all anew, since their size follows the count (BallField3D), and gives the
     * world room for them (`maxBodies`) and the thread count the flag asks for; that happens ahead of the step of the world. In the shaken mode the
     * objects never sleep and each fixed step moves the box; in the settled one they rest on shelves of the static body of this node. Once the state
     * is the one to measure it tells the StressContext, and from then on `--stress-churn` replaces the oldest objects every fixed step, each of its
     * shape and where it was. With `--stress-physics-floor=mesh` the box has a mesh collider of a model beside its box shape, on the same kinematic body.
     * Does nothing without a stress context (`FindStressContext`).
     *
     * The scene draws nothing in 3D unless `meshes` is set (a physics run measures the world, and a run that needs 3D refuses to measure where there is
     * none): then each object, the floor and the walls get a mesh or a model, read again at the next rebuild. `MeshRendererComponent` has no sphere
     * and no capsule, so those are rounded boxes of the same reach; the physics is exact.
     */
    class StressPhysics3DComponent : public IComponent {
        BE_CLASS(StressPhysics3DComponent, CATEGORY = logic)
    public:
        static constexpr auto defaultHullModel = "assets/models/physics_gem.glb"_intern;
        static constexpr auto defaultFloorModel = "assets/models/physics_floor.glb"_intern;

        StressPhysics3DComponent() = default;
        ~StressPhysics3DComponent() override = default;
        bool HasOnDraw() const override {
            return false;
        }

        void OnAttached() override;

        /// The files of the hull and of the mesh floor, for a test that has not the app's content mounted; before the first update
        void SetModelSources(PoolString hull, PoolString floor) {
            _hullModel = hull;
            _floorModel = floor;
        }

        /// The objects made so far (a test counts them)
        size_t GetObjectCount() const {
            return _objects.size();
        }

        /// The node of object @p index in the order of age, the oldest first
        SceneNode& GetObjectNode(size_t index) const {
            return *_objects[index].node;
        }

        BE_REFLECT_FIELD BE_FIELD_ATTRS(tooltip("Each object, the floor and the walls also draw in 3D (a ball and a capsule as rounded boxes); off, the scene draws nothing")) bool _meshes = false;

    private:
        struct Object {
            IntrusivePtr<SceneNode> node;
            StressPhysicsShape shape = StressPhysicsShape::Sphere;
            Vec3 respawn;  // where a churn makes its replacement, between the removal and that
        };

        void OnFixedUpdate(const SceneEvents::SceneFixedUpdateEvent& event);
        void OnUpdate(const SceneEvents::SceneUpdateEvent& event);

        /// Lays the box anew when the state moved
        void RebuildIfStale(const StressContext& context);
        /// Tells @p context that the state is the one to measure, once it is
        void MarkWhenReady(StressContext& context) const;
        /// Replaces the `settings.load.churn` oldest objects, or all when there are fewer, with new ones at rest where they were
        void Churn(const StressSettings& settings);
        void Rebuild(uint32_t count, const StressSettings& settings);
        void MakeShelves(uint32_t count, const StressSettings& settings);
        /// Finds the node `Box` once, remembers where it was authored and gives it the mesh floor the flag asks for
        void FindBox(const StressSettings& settings);
        /// Adds or takes away the pictures of the box's parts, as `_meshes` says
        void SyncBoxPictures();
        void MakeObject(Object& object, StressPhysicsShape shape, Vec3 centre, const StressSettings& settings);
        /// Gives the box the velocity that takes it along its shake in the coming step of @p deltaTime
        void Shake(float deltaTime);
        /// How much higher than the floor's plane the objects are laid
        float FloorRise(const StressSettings& settings) const;

        Vector<Object> _objects;  // oldest first
        Vector<IntrusivePtr<SceneNode>> _shelves;
        Vector<IntrusivePtr<SceneNode>> _boxPictures;  // children of the box's parts
        IntrusivePtr<SceneNode> _boxNode;
        IntrusivePtr<SceneNode> _floorMesh;  // the node of the mesh floor, made once when the flag asks for it
        IntrusivePtr<TransformComponent> _boxTransform;
        IntrusivePtr<RigidBodyComponent> _boxBody;
        Vec3 _boxRest;
        BallField3D _field;
        PoolString _hullModel = defaultHullModel;
        PoolString _floorModel = defaultFloorModel;
        uint64_t _builtVersion = 0;  // the StressState version the objects were laid for; 0 is never a version
        uint64_t _builtAtStep = 0;   // PhysicsWorld3D::GetStepCount() when they were laid
        bool _boxPictured = false;
    };

}  // namespace BECore::Stress
