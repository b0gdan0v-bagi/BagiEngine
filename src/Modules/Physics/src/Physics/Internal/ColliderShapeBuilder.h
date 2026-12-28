#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/FunctionRef.h>
#include <Physics/Components/CapsuleColliderComponent.h>
#include <Physics/Internal/PhysicsPose.h>
#include <box2d/collision.h>
#include <box2d/math_functions.h>
#include <cstdint>

namespace BECore {

    class SceneNode;

    /**
     * @brief Where the geometry of one collider goes in its body. Compared from step to step, so a write that moves or reshapes it shows
     *
     * A point `p` of the geometry, from the centre of the box of the collider's node moved by its offset, in the space of that node, is at
     * `bodyScale * (origin + turn (scale * (center + p)))` from the origin of the body.
     */
    struct ColliderPlacement {
        b2Vec2 boxSize{0.0f, 0.0f};  // of the node of the collider
        bool hasBox = false;
        b2Vec2 center{0.0f, 0.0f};     // the centre of that box moved by the offset, from the pivot of that node
        b2Vec2 scale{1.0f, 1.0f};      // of that node times those between it and the node of the body
        b2Rot turn = b2Rot_identity;   // of that node against the body
        b2Vec2 origin{0.0f, 0.0f};     // the pivot of that node from the pivot of the body's node, in the box space of the latter
        b2Vec2 bodyScale{1.0f, 1.0f};  // of the body's node times those above it
        float unitsPerMeter = 1.0f;
        bool onDynamicBody = false;

        [[nodiscard]] bool operator==(const ColliderPlacement& other) const;

        /// The point @p fromCentre of the geometry, in the body, in metres
        [[nodiscard]] b2Vec2 Map(b2Vec2 fromCentre) const;
        /// The point of the geometry that Map() puts at @p inBody; only where not IsFlat()
        [[nodiscard]] b2Vec2 Unmap(b2Vec2 inBody) const;
        /// The x and the y axis of the collider's node as the body sees them, scale included, in scene units
        [[nodiscard]] b2Vec2 MapAxisX() const;
        [[nodiscard]] b2Vec2 MapAxisY() const;
        /// True where a scale of zero leaves nothing to make
        [[nodiscard]] bool IsFlat() const;
    };

    /**
     * @brief The placement of a collider with the offset @p offset on @p node, in the body of @p bodyNode, which is that node or one above it
     *
     * `onDynamicBody` is left false: the caller knows the body.
     * @p aboveBody is ComposeAbove(bodyNode). Empty when a scale of a node between the two is not even and positive.
     */
    [[nodiscard]] Optional<ColliderPlacement> PlaceCollider(const SceneNode& bodyNode, const PhysicsFrame& aboveBody, const SceneNode& node, const Vec3& offset, float unitsPerMeter);

    /// The error of a collider PlaceCollider() gave no placement
    void ReportUnevenPlacement2D(ComponentProblems& problems);

    CORE_ENUM(ColliderShapeKind, uint8_t, None, Circle, Polygon, Capsule, Chain)

    /// What Box2D is to make of one collider, in metres from the origin of its body
    struct ColliderGeometry {
        ColliderShapeKind kind = ColliderShapeKind::None;
        b2Circle circle{};
        b2Polygon polygon{};
        b2Capsule capsule{};
        Vector<b2Vec2> chain;       // the points, in the order that leaves the solid side where the component has it
        b2Vec2 ghost1{0.0f, 0.0f};  // with ghost2: of an open chain
        b2Vec2 ghost2{0.0f, 0.0f};
        bool loop = false;
    };

    /**
     * @brief Makes the geometry of a collider: ColliderComponent::BuildShape() gives it in the scene units of its node, before any scale
     *
     * What Box2D cannot hold (too small, too far, not a number) gives no shape and an error in the problems. A scale of zero gives no shape and
     * no error.
     */
    class ColliderShapeBuilder {
    public:
        ColliderShapeBuilder(const ColliderPlacement& placement, ComponentProblems& problems) : _placement(placement), _problems(&problems) {}
        /// For a caller that tells nobody of a refusal and may ask every frame: no message is made, so nothing is allocated for one
        explicit ColliderShapeBuilder(const ColliderPlacement& placement) : _placement(placement) {}

        /// The size of the box of the collider's node, zero without a RectComponent
        [[nodiscard]] Vec2 GetBoxSize() const {
            return {_placement.boxSize.x, _placement.boxSize.y};
        }
        [[nodiscard]] bool HasBox() const {
            return _placement.hasBox;
        }

        /// No shape: @p field asks for a size of the box of the node, which has none
        void RefuseUnfitted(StringView field);
        /// No shape: the collider is a 3D shape (the convex hull or the mesh of a model), which a 2D world cannot take
        void RefuseThreeDimensional();

        /// A circle about the centre; it stays round under an uneven scale, as large as the larger side
        void AddCircle(float radius);
        /// A box about the centre with its sides along the axes of the node
        void AddBox(Vec2 size);
        /**
         * @brief A segment through the centre along @p axis of the node, rounded by @p radius, @p height long from end to end
         *
         * Along Z, and where the height leaves no segment, it is a circle. The radius is scaled across the axis and the height along it.
         */
        void AddCapsule(float radius, float height, CapsuleAxis axis);
        /// The convex hull of @p points, which are measured from the centre
        void AddPolygon(Span<const Vec2> points);
        /// The line through @p points, measured from the centre; Chain2DColliderComponent says which side of it is solid
        void AddChain(Span<const Vec2> points, bool loop);

        /// For a caller that builds every frame: lends the chain of the geometry the storage of @p storage, and a second call takes it back
        void SwapChainStorage(Vector<b2Vec2>& storage) {
            _geometry.chain.swap(storage);
            _geometry.chain.clear();
        }

        [[nodiscard]] const ColliderGeometry& GetGeometry() const {
            return _geometry;
        }

    private:
        /// True where the scales show the geometry as in a mirror
        [[nodiscard]] bool IsMirrored() const;
        /// The convex hull of @p points, in the body in metres, as the polygon of the shape; the number of its corners, 0 when there is none
        int32_t AddHull(Span<const b2Vec2> points, StringView field);
        /// No shape, because of @p field; @p message is asked for only where somebody is told
        void Refuse(StringView field, FunctionRef<String()> message);
        void RefuseChain(StringView field, FunctionRef<String()> message);

        const ColliderPlacement& _placement;
        ComponentProblems* _problems = nullptr;  // null where nobody is told
        ColliderGeometry _geometry;
    };

}  // namespace BECore
