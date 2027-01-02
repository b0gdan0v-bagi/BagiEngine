#pragma once

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Collision/Shape/ConvexShape.h>
#include <Jolt/Physics/Collision/Shape/Shape.h>
// clang-format on
#include <BECore/Math/Vec2.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Model/ModelResource.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Terrain/TerrainComponent.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <Physics/Components/CapsuleColliderComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Jolt/ModelShapeCache3D.h>
#include <Physics/Jolt/PhysicsPose3D.h>
#include <Physics/Jolt/TerrainShape3D.h>

/**
 * @file ColliderShapeBuilder3D.h
 * @brief The 3D twin of `Internal/ColliderShapeBuilder.h`: where a collider's geometry goes in its body, and the Jolt shape it makes
 */

namespace BECore {

    class ColliderComponent;
    class SceneNode;

    /**
     * @brief Where the geometry of one collider goes in its body. Compared from step to step, so a write that moves or reshapes it shows
     *
     * A point `p` of the geometry, in the space of the collider's node and measured from its position moved by the offset, is at
     * `bodyScale * node.Apply(offset + p) / unitsPerMeter` in the space of the body's node, in metres. There is no pivot: the origin of a node is
     * its position, and the box of its RectComponent only supplies the sizes that are 0.
     */
    struct ColliderPlacement3D {
        Vec2 boxSize;  // of the RectComponent of the collider's node, zero without one
        bool hasBox = false;
        Vec3 offset;             // from the position of the collider's node, in its space
        PhysicsFrame3D node;     // from the space of the collider's node into that of the body's node, its own transform included; the scale is even
        float bodyScale = 1.0f;  // of the body's node times those above it; even
        float unitsPerMeter = 1.0f;
        bool onDynamicBody = false;
        // These two are given for a collider of a terrain only (PlaceOnGround3D()), so that no other shape is made anew for them
        bool onKinematicBody = false;
        JPH::Quat bodyTurn = JPH::Quat::sIdentity();  // of the body in the scene, which the ground does not follow

        [[nodiscard]] bool operator==(const ColliderPlacement3D& other) const;

        /// How many metres of the body one unit of the collider's geometry is
        [[nodiscard]] float MetresPerUnit() const {
            return bodyScale * node.scale / unitsPerMeter;
        }
        /// The centre of the geometry in the body, in metres
        [[nodiscard]] JPH::Vec3 Centre() const;
    };

    /**
     * @brief The placement of a collider with the offset @p offset on @p node, in the body of @p bodyNode, which is that node or one above it
     *
     * `onDynamicBody` is left false: the caller knows the body. @p aboveBody is ComposeAbove3D(bodyNode). Empty when the scale of the body's node
     * or of a node down to the collider's is not even and positive: 3D shapes carry the scale in their sizes, so an uneven one cannot be had.
     */
    [[nodiscard]] Optional<ColliderPlacement3D> PlaceCollider3D(const SceneNode& bodyNode, const PhysicsFrame3D& aboveBody, const SceneNode& node, const Vec3& offset, float unitsPerMeter);

    /// The terrain a shape was made from. Compared from step to step, so a terrain that changed, came, left or was switched off shows
    struct ColliderGround3D {
        IntrusivePtr<const TerrainComponent> terrain;  // held, so that a component made later is never at its address
        uint32_t revision = 0;
        bool isEnabled = false;

        [[nodiscard]] bool operator==(const ColliderGround3D&) const = default;
    };

    /// The ground of @p collider as it is now: empty for every collider but that of a terrain, and for one whose node has none
    [[nodiscard]] ColliderGround3D ReadColliderGround3D(const ColliderComponent& collider);

    /// Gives @p placement, in a body of the type @p type turned by @p bodyTurn, what only the collider of @p ground reads; nothing without a terrain
    void PlaceOnGround3D(ColliderPlacement3D& placement, const ColliderGround3D& ground, RigidBodyType type, const JPH::Quat& bodyTurn);

    /// The error for a collider that PlaceCollider3D() gives no placement
    void ReportUnevenPlacement3D(ComponentProblems& problems);

    /// The error for a collider whose BuildShape() gave a ColliderShapeBuilder3D no request: a 2D shape
    void ReportFlatShape3D(ComponentProblems& problems);

    /// The model @p path names, loaded (the resource manager keeps one per path, so every collider of a model gets the same object); null for
    /// an empty path or a file that does not load, which the loader logs
    [[nodiscard]] IntrusivePtr<ModelResource> LoadColliderModel3D(PoolString path);

    /**
     * @brief Makes the Jolt shape of a collider: ColliderComponent::BuildShape() gives it in the scene units of its node, before any scale
     *
     * What Jolt cannot hold (too small, too far, not a number) gives no shape and an error in the problems. The shape has the density given, so
     * that a body's compound adds the masses; it is a RotatedTranslatedShape only where it is off the body's origin or turned, and the scale is
     * in its sizes (no ScaledShape).
     */
    class ColliderShapeBuilder3D {
    public:
        /// @p density is in kilograms per cubic metre, as CheckMaterial() gives it
        ColliderShapeBuilder3D(const ColliderPlacement3D& placement, float density, ComponentProblems& problems) : _placement(placement), _density(density), _problems(&problems) {}
        /// For a caller that tells nobody of a refusal: no message is made
        ColliderShapeBuilder3D(const ColliderPlacement3D& placement, float density) : _placement(placement), _density(density) {}

        /// The size of the box of the collider's node, zero without a RectComponent
        [[nodiscard]] Vec2 GetBoxSize() const {
            return _placement.boxSize;
        }
        [[nodiscard]] bool HasBox() const {
            return _placement.hasBox;
        }

        /// No shape: @p field asks for a size of the box of the node, which has none
        void RefuseUnfitted(StringView field);

        void AddSphere(float radius);
        /// A box about the centre with its sides along the axes of the node; @p size is the full sides
        void AddBox(Vec3 size);
        /// A segment through the centre along @p axis of the node, rounded by @p radius, @p height long from end to end; a sphere where the height
        /// leaves no segment
        void AddCapsule(float radius, float height, CapsuleAxis axis);

        /**
         * @brief The model a ConvexHullColliderComponent or a MeshColliderComponent builds from, and the cache that cooks it
         *
         * @p model is null when @p path is empty or the file did not load; @p path is only for the message. The cache is the caller's and outlives
         * the builder.
         */
        void SetModel(IntrusivePtr<ModelResource> model, PoolString path, ModelShapeCache3D& cache) {
            _model = std::move(model);
            _modelPath = path;
            _cache = &cache;
        }

        /// The convex hull of the model, or one per collision part where it has them, with the density of the collider; no shape (an error) for a model
        /// that is missing, flat or cannot be cooked
        void AddConvexHull();
        /// The triangles of the model as one shape with no mass; refused on a dynamic body, which would have none to move by
        void AddMesh();
        /// No shape: a mesh has no inside, so a sensor of it cannot tell what is in it
        void RefuseMeshSensor();

        /// The shape AddHeightField() takes when it is made, and of the ground and for the scale asked; null for none. The leaf user data goes into that very
        /// shape, so only the builder of the one collider it was made for may be given it
        void SetTerrainAhead(IntrusivePtr<TerrainShapeBuild3D> ahead) {
            _ahead = std::move(ahead);
        }

        /**
         * @brief The samples of @p terrain as a height field where the terrain is drawn: not turned or scaled by any node, the offset not read
         *
         * Refused without a terrain and on a body that is not static. A terrain that is disabled or has no ground gives no shape and no error: its
         * own findings say why it has none.
         */
        void AddHeightField(const TerrainComponent* terrain);
        /// No shape: a height field has no inside either
        void RefuseTerrainSensor();

        /// The user data of the leaf shape of every shape made from now on (inside the RotatedTranslatedShape, so that the sub shape of a body's compound
        /// gives it back); 0 is none
        void SetLeafUserData(uint64_t userData) {
            _userData = userData;
        }

        /// True once BuildShape() asked for a shape, even one that was refused; a collider that never asks has none in 3D
        [[nodiscard]] bool WasAsked() const {
            return _asked;
        }

        /// True where the shape is of several collision parts of a model, which its collider touches and is seen with as one
        [[nodiscard]] bool IsMadeOfParts() const {
            return _madeOfParts;
        }

        /// The shape; null where none was made
        [[nodiscard]] const JPH::ShapeRefC& GetShape() const {
            return _shape;
        }

    private:
        /// No shape, because of @p field; @p message is asked for only where somebody is told
        void Refuse(StringView field, FunctionRef<String()> message);
        /// True where the centre and the geometry that reaches @p extent metres from it are near enough to the body and a number
        [[nodiscard]] bool IsWithinReach(float extent) const;
        /// Gives @p shape the user data of the collider and, where it is convex, its density
        void Dress(JPH::Shape& shape) const;
        /// Keeps @p shape (dressed) turned by @p inner in its own axes, placed as the placement says
        void Place(JPH::Ref<JPH::Shape> shape, const JPH::Quat& inner);
        /// The cooked shape of @p kind of the model, placed; an error for what cannot be had
        void AddModelShape(ModelShapeKind3D kind);

        const ColliderPlacement3D& _placement;
        float _density = 0.0f;
        ComponentProblems* _problems = nullptr;  // null where nobody is told
        bool _asked = false;
        bool _madeOfParts = false;
        uint64_t _userData = 0;
        IntrusivePtr<ModelResource> _model;
        PoolString _modelPath;
        ModelShapeCache3D* _cache = nullptr;
        IntrusivePtr<TerrainShapeBuild3D> _ahead;
        JPH::ShapeRefC _shape;
    };

    /// The shape of a body made of @p shapes: the one shape itself, several in a MutableCompoundShape (the masses add up), null for none
    [[nodiscard]] JPH::ShapeRefC CombineShapes3D(Span<const JPH::ShapeRefC> shapes);

}  // namespace BECore
