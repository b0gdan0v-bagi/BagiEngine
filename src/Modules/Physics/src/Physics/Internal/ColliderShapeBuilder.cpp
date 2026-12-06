#include "ColliderShapeBuilder.h"

#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <Physics/Internal/PhysicsRules.h>
#include <box2d/box2d.h>
#include <cmath>

namespace BECore {

    namespace {

        /// A side or a radius in metres that Box2D can hold
        bool IsUsableLength(float metres) {
            return std::isfinite(metres) && metres >= B2_LINEAR_SLOP;
        }

        /// A point of a body in metres, with @p extent around it, that is near enough
        bool IsWithinReach(b2Vec2 point, float extent) {
            return std::abs(point.x) + extent <= PhysicsLimits::kMaxMetres && std::abs(point.y) + extent <= PhysicsLimits::kMaxMetres;
        }

        String TooSmall(StringView field, StringView shape, float metres) {
            return Format("'{}' gives a {} of {} m, and the least Box2D holds is {} m: no shape is made", field, shape, metres, B2_LINEAR_SLOP);
        }

        String OutOfReach(StringView field) {
            return Format("with this '{}', the offset and the scales the shape reaches farther than {} m from its body, or is not a number: no shape is made", field, PhysicsLimits::kMaxMetres);
        }

    }  // namespace

    bool ColliderPlacement::operator==(const ColliderPlacement& other) const {
        const auto same = [](b2Vec2 left, b2Vec2 right) { return left.x == right.x && left.y == right.y; };
        return hasBox == other.hasBox && unitsPerMeter == other.unitsPerMeter && turn.c == other.turn.c && turn.s == other.turn.s && same(boxSize, other.boxSize) && same(center, other.center) &&
               same(scale, other.scale) && same(origin, other.origin) && same(bodyScale, other.bodyScale);
    }

    Optional<ColliderPlacement> PlaceCollider(const SceneNode& bodyNode, const PhysicsFrame& aboveBody, const SceneNode& node, const Vec3& offset, float unitsPerMeter) {
        ColliderPlacement placement;
        placement.hasBox = node.FindRect() != nullptr;
        placement.boxSize = PhysicsBoxSize(node);
        const b2Vec2 pivot = PhysicsBoxPivot(node);
        placement.center = b2Add(b2Sub(b2MulSV(0.5f, placement.boxSize), pivot), {offset.x, offset.y});
        placement.unitsPerMeter = unitsPerMeter;
        const TransformComponent* const bodyTransform = bodyNode.FindTransform();
        const Vec2 bodyScale = bodyTransform != nullptr ? bodyTransform->GetScale2D() : Vec2{1.0f, 1.0f};
        placement.bodyScale = b2MulSV(aboveBody.scale, {bodyScale.x, bodyScale.y});
        if (&node == &bodyNode) {
            return placement;
        }
        const Optional<PhysicsFrame> between = ComposeBetween(bodyNode, node);
        if (!between) {
            return {};
        }
        // A node without a transform passes through: its box space is that of its parent
        const TransformComponent* const transform = node.FindTransform();
        const Vec2 position = transform != nullptr ? transform->GetPosition2D() : Vec2{};
        const Vec2 scale = transform != nullptr ? transform->GetScale2D() : Vec2{1.0f, 1.0f};
        const b2Rot heading = transform != nullptr ? PhysicsHeading(transform->GetRotation()) : b2Rot_identity;
        placement.origin = b2Sub(between->Apply(b2Add({position.x, position.y}, pivot)), PhysicsBoxPivot(bodyNode));
        placement.turn = b2NormalizeRot(b2MulRot(between->rotation, heading));
        placement.scale = b2MulSV(between->scale, {scale.x, scale.y});
        return placement;
    }

    void ColliderShapeBuilder::Refuse(StringView field, StringView message) {
        _problems.Add(ContentSeverity::Error, field, message);
    }

    void ColliderShapeBuilder::RefuseUnfitted(StringView field) {
        Refuse(field, Format("'{}' of 0 fits the box of the node, which has no RectComponent: no shape is made", field));
    }

    b2Vec2 ColliderShapeBuilder::Map(b2Vec2 fromCentre) const {
        const b2Vec2 scaled = b2Mul(_placement.scale, b2Add(_placement.center, fromCentre));
        const b2Vec2 point = b2Mul(_placement.bodyScale, b2Add(_placement.origin, b2RotateVector(_placement.turn, scaled)));
        return {point.x / _placement.unitsPerMeter, point.y / _placement.unitsPerMeter};
    }

    b2Vec2 ColliderShapeBuilder::MapAxisX() const {
        return b2Mul(_placement.bodyScale, b2RotateVector(_placement.turn, {_placement.scale.x, 0.0f}));
    }

    b2Vec2 ColliderShapeBuilder::MapAxisY() const {
        return b2Mul(_placement.bodyScale, b2RotateVector(_placement.turn, {0.0f, _placement.scale.y}));
    }

    bool ColliderShapeBuilder::IsFlat() const {
        return _placement.scale.x == 0.0f || _placement.scale.y == 0.0f || _placement.bodyScale.x == 0.0f || _placement.bodyScale.y == 0.0f;
    }

    void ColliderShapeBuilder::AddCircle(float radius) {
        if (IsFlat()) {
            return;
        }
        const float stretch = eastl::max(b2Length(MapAxisX()), b2Length(MapAxisY()));
        const b2Circle circle{Map({0.0f, 0.0f}), radius * stretch / _placement.unitsPerMeter};
        if (circle.radius < B2_LINEAR_SLOP) {
            Refuse("radius", TooSmall("radius", "circle radius", circle.radius));
        } else if (!std::isfinite(circle.radius) || !IsWithinReach(circle.center, circle.radius)) {
            Refuse("radius", OutOfReach("radius"));
        } else {
            _geometry.kind = ColliderShapeKind::Circle;
            _geometry.circle = circle;
        }
    }

    void ColliderShapeBuilder::AddBox(Vec2 size) {
        if (IsFlat()) {
            return;
        }
        // Turned under an uneven scale the box is a parallelogram
        const bool turned = _placement.turn.s != 0.0f || _placement.turn.c != 1.0f;
        if (turned && std::abs(_placement.bodyScale.x) != std::abs(_placement.bodyScale.y)) {
            const b2Vec2 half{0.5f * size.x, 0.5f * size.y};
            const b2Vec2 corners[] = {Map({-half.x, -half.y}), Map({half.x, -half.y}), Map(half), Map({-half.x, half.y})};
            AddHull(corners, "size");
            return;
        }
        const float halfWidth = 0.5f * std::abs(size.x * _placement.scale.x * _placement.bodyScale.x) / _placement.unitsPerMeter;
        const float halfHeight = 0.5f * std::abs(size.y * _placement.scale.y * _placement.bodyScale.y) / _placement.unitsPerMeter;
        const b2Vec2 center = Map({0.0f, 0.0f});
        if (halfWidth < B2_LINEAR_SLOP || halfHeight < B2_LINEAR_SLOP) {
            Refuse("size", TooSmall("size", "half side", eastl::min(halfWidth, halfHeight)));
        } else if (!IsUsableLength(halfWidth) || !IsUsableLength(halfHeight) || !IsWithinReach(center, halfWidth + halfHeight)) {
            Refuse("size", OutOfReach("size"));
        } else {
            _geometry.kind = ColliderShapeKind::Polygon;
            _geometry.polygon = b2MakeOffsetBox(halfWidth, halfHeight, center, turned ? b2NormalizeRot({MapAxisX().x, MapAxisX().y}) : b2Rot_identity);
        }
    }

    void ColliderShapeBuilder::AddHull(Span<const b2Vec2> points, StringView field) {
        for (const b2Vec2 point : points) {
            if (!IsWithinReach(point, 0.0f)) {
                Refuse(field, OutOfReach(field));
                return;
            }
        }
        const b2Hull hull = b2ComputeHull(points.data(), static_cast<int32_t>(points.size()));
        // Far from the origin of a body the rounding can leave a hull that Box2D would assert on
        if (hull.count < 3 || !b2ValidateHull(&hull)) {
            Refuse(field, Format("'{}' gives no convex area that Box2D holds (points closer than {} m, or all on a line): no shape is made", field, B2_LINEAR_SLOP));
            return;
        }
        _geometry.kind = ColliderShapeKind::Polygon;
        _geometry.polygon = b2MakePolygon(&hull, 0.0f);
    }

}  // namespace BECore
