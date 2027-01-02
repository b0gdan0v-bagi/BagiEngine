#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>
#include <Physics/PhysicsVec3.h>
#include <cstdint>

namespace BECore {

    class ColliderShapeBuilder;
    class SceneNode;
    class ColliderShapeBuilder3D;
    class PhysicsWorld2D;
    class PhysicsWorld3D;
    class TerrainComponent;
    class TerrainShapeBuild3D;

    /**
     * @brief The base of a shape of a body: that of the RigidBodyComponent of its node, else of the nearest node above with one; without one, and
     * while it is disabled, it takes no part in the physics world
     *
     * The geometry is measured from the centre of the node's box moved by `offset`, in the space of the node, and is scaled by its scale and by
     * those of the nodes up to the body and above it; the scales between its node and the node of the body are even and positive, else no shape
     * is made. Two shapes meet when the layer of each is in the mask of the other.
     *
     * The shapes of sizes are the sphere, box and capsule (both worlds), the 2D polygon and chain, and in 3D alone the convex hull and the mesh of a
     * model (`ModelColliderComponent`) and the ground of a terrain (`TerrainColliderComponent`). A shape of a world the scene has not gets an error and
     * no shape.
     *
     * With `reportContacts` the collider is told of its contacts by a PhysicsContactEvent (`Physics/PhysicsContacts.h`).
     *
     * `enterAction`, `exitAction` and `hitAction` name the `InputEvents::ActionEvent` it sends when it begins to touch a shape (a sensor: to
     * see one), when that ends, and at a hit no slower than `hitActionMinSpeed`; they need no `reportContacts` (`Physics/CLAUDE.md`, "Contacts").
     */
    class ColliderComponent : public IComponent {
        BE_CLASS(ColliderComponent, ICON = shapes, CATEGORY = physics)
    public:
        ColliderComponent() = default;
        ~ColliderComponent() override = default;

        void OnAttached() override;
        void OnDetached() override;
        void OnPropertyWritten(StringView field) override;
        void ReportProblems(const SceneNode& node, ComponentProblems& problems) const override;
        bool WantsInspectorWrites() const override {
            return true;
        }
        /// In a 3D scene an origin shift moves a body's node whatever box is on it
        bool IsSpatial() const override;
        bool HasOnDraw() const override {
            return false;
        }

        BE_CPP_ONLY("a script reads the field offset") [[nodiscard]] Vec3 GetOffset() const {
            return _offset;
        }
        /// In kilograms per square metre in a 2D world and per cubic metre in a 3D one: what the mass of a dynamic body is made of
        BE_CPP_ONLY("a script reads the field density") [[nodiscard]] float GetDensity() const {
            return _density;
        }
        /// In a 3D world a body has one friction and one restitution, those of its first collider that has a shape
        BE_CPP_ONLY("a script reads the field friction") [[nodiscard]] float GetFriction() const {
            return _friction;
        }
        BE_CPP_ONLY("a script reads the field restitution") [[nodiscard]] float GetRestitution() const {
            return _restitution;
        }
        /// True for a shape that pushes nothing and nothing pushes; both worlds report what enters and leaves it
        BE_CPP_ONLY("a script reads the field sensor") [[nodiscard]] bool IsSensor() const {
            return _sensor;
        }
        /// True for a collider whose contacts are sent as events; the arrays of the world hold them either way
        BE_CPP_ONLY("a script reads the field reportContacts") [[nodiscard]] bool ReportsContacts() const {
            return _reportContacts;
        }
        /// Empty is no action, here and for the two below
        BE_CPP_ONLY("a script reads the field enterAction") [[nodiscard]] PoolString GetEnterAction() const {
            return _enterAction;
        }
        BE_CPP_ONLY("a script reads the field exitAction") [[nodiscard]] PoolString GetExitAction() const {
            return _exitAction;
        }
        BE_CPP_ONLY("a script reads the field hitAction") [[nodiscard]] PoolString GetHitAction() const {
            return _hitAction;
        }
        /// In scene units per second
        BE_CPP_ONLY("a script reads the field hitActionMinSpeed") [[nodiscard]] float GetHitActionMinSpeed() const {
            return _hitActionMinSpeed;
        }
        /// Empty is the layer "Default"
        BE_CPP_ONLY("a script reads the field collisionLayer") [[nodiscard]] PoolString GetCollisionLayer() const {
            return _collisionLayer;
        }
        /// The layers the shape meets; empty is every one
        BE_CPP_ONLY("a call carries no Span") [[nodiscard]] Span<const PoolString> GetCollisionMask() const {
            return {_collisionMask.data(), _collisionMask.size()};
        }

        /// Gives @p builder the geometry of the shape
        BE_CPP_ONLY("engine: the physics worlds and the debug draw build the shape") virtual void BuildShape(ColliderShapeBuilder& builder) const = 0;
        /// Gives @p builder the geometry of the shape in a 3D world; the default gives none, for a shape that only a 2D world has
        BE_CPP_ONLY("engine: the physics worlds and the debug draw build the shape") virtual void BuildShape(ColliderShapeBuilder3D& builder) const;
        /// The file the shape of @p node (this collider's node) is made from: empty for a shape of sizes, the model of a ModelColliderComponent. The
        /// 3D sync compares it at every step, so a collider made from a model is made anew when it changes
        BE_CPP_ONLY("engine: the physics worlds make the shape from this file") [[nodiscard]] virtual PoolString GetModelPath(const SceneNode& node) const;
        /// The terrain the shape of @p node (this collider's node) is made from: null for every collider but a TerrainColliderComponent. The 3D sync
        /// compares it and its revision at every step
        BE_CPP_ONLY("engine: the 3D physics world builds the ground from it") [[nodiscard]] virtual const TerrainComponent* FindTerrain(const SceneNode& node) const;
        /// The shape of that terrain that PrepareAttach() had made, handed over: null from then on, for every other collider and for one not prepared
        BE_CPP_ONLY("engine: the 3D physics world takes it in its step") [[nodiscard]] virtual IntrusivePtr<TerrainShapeBuild3D> TakeTerrainAhead();
        /// True for a shape that only a 3D world makes: with no world to ask (a node file) its findings are those of a 3D one
        BE_CPP_ONLY("engine: the problem report asks which world the shape needs") [[nodiscard]] virtual bool IsThreeDimensionalOnly() const;

    private:
        template <typename Record, bool kIn3D>
        friend class PhysicsRecords;

        BE_REFLECT_FIELD PhysicsVec3 _offset;
        BE_REFLECT_FIELD float _density = 1.0f;
        BE_REFLECT_FIELD float _friction = 0.6f;
        BE_REFLECT_FIELD float _restitution = 0.0f;
        BE_REFLECT_FIELD bool _sensor = false;
        BE_REFLECT_FIELD bool _reportContacts = false;
        BE_REFLECT_FIELD PoolString _enterAction;
        BE_REFLECT_FIELD PoolString _exitAction;
        BE_REFLECT_FIELD PoolString _hitAction;
        BE_REFLECT_FIELD float _hitActionMinSpeed = 0.0f;
        BE_REFLECT_FIELD PoolString _collisionLayer;
        BE_REFLECT_FIELD Vector<PoolString> _collisionMask;
        // Registered with the 2D and the 3D system of its scene alike: the one whose world component the scene has runs
        PhysicsWorld2D* _world = nullptr;
        PhysicsWorld3D* _world3D = nullptr;
        uint32_t _physicsRecord = 0;    // its record in _world
        uint32_t _physicsRecord3D = 0;  // and in _world3D
    };

}  // namespace BECore
