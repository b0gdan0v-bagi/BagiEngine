#pragma once

#include <BECore/Math/Vec2.h>
#include <box2d/id.h>
#include <box2d/types.h>

namespace BECore {

    /// Where the geometry of one collider goes in its body
    struct ColliderPlacement {
        b2Vec2 boxSize{0.0f, 0.0f};  // of the node of the collider
        b2Vec2 center{0.0f, 0.0f};   // the centre of that box moved by the offset of the collider, from the origin of the body, before the scale
        b2Vec2 scale{1.0f, 1.0f};    // of the node times those above it
        float unitsPerMeter = 1.0f;
    };

    /**
     * @brief Makes the Box2D shape of a collider: ColliderComponent::BuildShape() gives the geometry in the scene units of its node, before any scale
     *
     * A shape with no area Box2D can hold (a side or a radius under its slop, a number that is not finite) is not made.
     */
    class ColliderShapeBuilder {
    public:
        ColliderShapeBuilder(b2BodyId body, const b2ShapeDef& definition, const ColliderPlacement& placement) : _body(body), _definition(definition), _placement(placement) {}

        /// The size of the box of the collider's node, zero without a RectComponent
        [[nodiscard]] Vec2 GetBoxSize() const {
            return {_placement.boxSize.x, _placement.boxSize.y};
        }

        /// A circle about the centre; it stays round under an uneven scale, as large as the larger side
        void AddCircle(float radius);
        /// A box about the centre with its sides along the axes of the node
        void AddBox(Vec2 size);

        /// The shape made, null when there is none
        [[nodiscard]] b2ShapeId GetShape() const {
            return _shape;
        }

    private:
        /// The centre in the body, in metres
        [[nodiscard]] b2Vec2 GetCenter() const;

        b2BodyId _body;
        const b2ShapeDef& _definition;
        ColliderPlacement _placement;
        b2ShapeId _shape = b2_nullShapeId;
    };

}  // namespace BECore
