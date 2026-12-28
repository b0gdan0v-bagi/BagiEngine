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

        /// What every problem of a chain says
        constexpr StringView kChainIs2D = "(a chain is a 2D shape, which a 3D world cannot take)";

        constexpr int32_t kMinPolygonPoints = 3;
        constexpr size_t kMinOpenChainPoints = 2;
        constexpr size_t kMinLoopChainPoints = 3;

    }  // namespace

    bool ColliderPlacement::operator==(const ColliderPlacement& other) const {
        const auto same = [](b2Vec2 left, b2Vec2 right) { return left.x == right.x && left.y == right.y; };
        return hasBox == other.hasBox && onDynamicBody == other.onDynamicBody && unitsPerMeter == other.unitsPerMeter && turn.c == other.turn.c && turn.s == other.turn.s &&
               same(boxSize, other.boxSize) && same(center, other.center) && same(scale, other.scale) && same(origin, other.origin) && same(bodyScale, other.bodyScale);
    }

    b2Vec2 ColliderPlacement::Map(b2Vec2 fromCentre) const {
        const b2Vec2 scaled = b2Mul(scale, b2Add(center, fromCentre));
        const b2Vec2 point = b2Mul(bodyScale, b2Add(origin, b2RotateVector(turn, scaled)));
        return {point.x / unitsPerMeter, point.y / unitsPerMeter};
    }

    b2Vec2 ColliderPlacement::Unmap(b2Vec2 inBody) const {
        const b2Vec2 fromOrigin{inBody.x * unitsPerMeter / bodyScale.x - origin.x, inBody.y * unitsPerMeter / bodyScale.y - origin.y};
        const b2Vec2 scaled = b2InvRotateVector(turn, fromOrigin);
        return {scaled.x / scale.x - center.x, scaled.y / scale.y - center.y};
    }

    b2Vec2 ColliderPlacement::MapAxisX() const {
        return b2Mul(bodyScale, b2RotateVector(turn, {scale.x, 0.0f}));
    }

    b2Vec2 ColliderPlacement::MapAxisY() const {
        return b2Mul(bodyScale, b2RotateVector(turn, {0.0f, scale.y}));
    }

    bool ColliderPlacement::IsFlat() const {
        return scale.x == 0.0f || scale.y == 0.0f || bodyScale.x == 0.0f || bodyScale.y == 0.0f;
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

    void ReportUnevenPlacement2D(ComponentProblems& problems) {
        problems.Add(ContentSeverity::Error, {}, "a scale between the body and the collider is not even and positive: no shape is made");
    }

    void ColliderShapeBuilder::Refuse(StringView field, FunctionRef<String()> message) {
        if (_problems != nullptr) {
            _problems->Add(ContentSeverity::Error, field, message());
        }
    }

    void ColliderShapeBuilder::RefuseUnfitted(StringView field) {
        Refuse(field, [&] { return Format("'{}' of 0 fits the box of the node, which has no RectComponent: no shape is made", field); });
    }

    void ColliderShapeBuilder::RefuseThreeDimensional() {
        Refuse({}, [] { return String("a 3D shape: this scene has a 2D world, which makes no shape of it"); });
    }

    void ColliderShapeBuilder::AddCircle(float radius) {
        if (_placement.IsFlat()) {
            return;
        }
        const float stretch = eastl::max(b2Length(_placement.MapAxisX()), b2Length(_placement.MapAxisY()));
        const b2Circle circle{_placement.Map({0.0f, 0.0f}), radius * stretch / _placement.unitsPerMeter};
        if (circle.radius < B2_LINEAR_SLOP) {
            Refuse("radius", [&] { return TooSmall("radius", "circle radius", circle.radius); });
        } else if (!std::isfinite(circle.radius) || !IsWithinReach(circle.center, circle.radius)) {
            Refuse("radius", [] { return DescribeShapeOutOfReach("radius"); });
        } else {
            _geometry.kind = ColliderShapeKind::Circle;
            _geometry.circle = circle;
        }
    }

    void ColliderShapeBuilder::AddBox(Vec2 size) {
        if (_placement.IsFlat()) {
            return;
        }
        // Turned under an uneven scale the box is a parallelogram
        const bool turned = _placement.turn.s != 0.0f || _placement.turn.c != 1.0f;
        if (turned && std::abs(_placement.bodyScale.x) != std::abs(_placement.bodyScale.y)) {
            const b2Vec2 half{0.5f * size.x, 0.5f * size.y};
            const b2Vec2 corners[] = {_placement.Map({-half.x, -half.y}), _placement.Map({half.x, -half.y}), _placement.Map(half), _placement.Map({-half.x, half.y})};
            AddHull(corners, "size");
            return;
        }
        const float halfWidth = 0.5f * std::abs(size.x * _placement.scale.x * _placement.bodyScale.x) / _placement.unitsPerMeter;
        const float halfHeight = 0.5f * std::abs(size.y * _placement.scale.y * _placement.bodyScale.y) / _placement.unitsPerMeter;
        const b2Vec2 center = _placement.Map({0.0f, 0.0f});
        if (halfWidth < B2_LINEAR_SLOP || halfHeight < B2_LINEAR_SLOP) {
            Refuse("size", [&] { return TooSmall("size", "half side", eastl::min(halfWidth, halfHeight)); });
        } else if (!IsUsableLength(halfWidth) || !IsUsableLength(halfHeight) || !IsWithinReach(center, halfWidth + halfHeight)) {
            Refuse("size", [] { return DescribeShapeOutOfReach("size"); });
        } else {
            _geometry.kind = ColliderShapeKind::Polygon;
            _geometry.polygon = b2MakeOffsetBox(halfWidth, halfHeight, center, turned ? b2NormalizeRot({_placement.MapAxisX().x, _placement.MapAxisX().y}) : b2Rot_identity);
        }
    }

    bool ColliderShapeBuilder::IsMirrored() const {
        return (_placement.scale.x < 0.0f) != (_placement.scale.y < 0.0f) != ((_placement.bodyScale.x < 0.0f) != (_placement.bodyScale.y < 0.0f));
    }

    void ColliderShapeBuilder::AddCapsule(float radius, float height, CapsuleAxis axis) {
        if (_placement.IsFlat()) {
            return;
        }
        if (height < 0.0f) {
            Refuse("height", [&] { return Format("'height' is {}, below 0: no shape is made", height); });
            return;
        }
        if (axis == CapsuleAxis::Z || height <= 2.0f * radius) {
            AddCircle(radius);
            return;
        }
        const b2Vec2 along = axis == CapsuleAxis::X ? _placement.MapAxisX() : _placement.MapAxisY();
        const float acrossStretch = b2Length(axis == CapsuleAxis::X ? _placement.MapAxisY() : _placement.MapAxisX());
        const float round = radius * acrossStretch / _placement.unitsPerMeter;
        const float half = 0.5f * height * b2Length(along) / _placement.unitsPerMeter - round;
        const b2Vec2 center = _placement.Map({0.0f, 0.0f});
        if (round < B2_LINEAR_SLOP) {
            Refuse("radius", [&] { return TooSmall("radius", "capsule radius", round); });
        } else if (!std::isfinite(round) || !std::isfinite(half) || !IsWithinReach(center, eastl::max(half, 0.0f) + round)) {
            Refuse("height", [] { return DescribeShapeOutOfReach("height"); });
        } else if (2.0f * half <= B2_LINEAR_SLOP) {
            // The scales left no segment between the round ends
            _geometry.kind = ColliderShapeKind::Circle;
            _geometry.circle = {center, round};
        } else {
            const b2Vec2 reach = b2MulSV(half, b2Normalize(along));
            _geometry.kind = ColliderShapeKind::Capsule;
            _geometry.capsule = {b2Sub(center, reach), b2Add(center, reach), round};
        }
    }

    void ColliderShapeBuilder::AddPolygon(Span<const Vec2> points) {
        if (_placement.IsFlat()) {
            return;
        }
        const auto count = static_cast<int32_t>(points.size());
        if (count < kMinPolygonPoints || count > B2_MAX_POLYGON_VERTICES) {
            Refuse("points", [&] { return Format("'points' holds {}, and a polygon takes {} to {}: no shape is made", count, kMinPolygonPoints, B2_MAX_POLYGON_VERTICES); });
            return;
        }
        b2Vec2 mapped[B2_MAX_POLYGON_VERTICES];
        for (int32_t i = 0; i < count; ++i) {
            mapped[i] = _placement.Map({points[i].x, points[i].y});
        }
        const int32_t corners = AddHull({mapped, static_cast<size_t>(count)}, "points");
        if (_problems != nullptr && corners != 0 && corners < count) {
            _problems->Add(ContentSeverity::Warning, "points",
                           Format("the shape is the convex hull of 'points', which leaves out {} of {} (inside it, on an edge or on another)", count - corners, count));
        }
    }

    void ColliderShapeBuilder::RefuseChain(StringView field, FunctionRef<String()> message) {
        Refuse(field, [&] { return Format("{}: no shape is made {}", message(), kChainIs2D); });
    }

    void ColliderShapeBuilder::AddChain(Span<const Vec2> points, bool loop) {
        if (_placement.IsFlat()) {
            return;
        }
        if (_placement.onDynamicBody) {
            RefuseChain({}, [] { return String("a chain has no mass, so a dynamic body cannot take it"); });
            return;
        }
        const size_t least = loop ? kMinLoopChainPoints : kMinOpenChainPoints;
        if (points.size() < least) {
            RefuseChain("points", [&] { return Format("'points' holds {}, and {} takes at least {}", points.size(), loop ? "a loop" : "an open chain", least); });
            return;
        }
        Vector<b2Vec2>& chain = _geometry.chain;
        chain.reserve(points.size());
        for (const Vec2 point : points) {
            chain.push_back(_placement.Map({point.x, point.y}));
        }
        // The solid side goes with the order of the points, which a mirror turns round
        if (IsMirrored()) {
            eastl::reverse(chain.begin(), chain.end());
        }
        const size_t count = chain.size();
        // The ghost points of an open chain continue its end segments
        _geometry.ghost1 = loop ? chain.back() : b2Sub(b2MulSV(2.0f, chain[0]), chain[1]);
        _geometry.ghost2 = loop ? chain.front() : b2Sub(b2MulSV(2.0f, chain[count - 1]), chain[count - 2]);
        if (!IsWithinReach(_geometry.ghost1, 0.0f) || !IsWithinReach(_geometry.ghost2, 0.0f) || !eastl::all_of(chain.begin(), chain.end(), [](b2Vec2 point) { return IsWithinReach(point, 0.0f); })) {
            RefuseChain("points", [] { return DescribeShapeOutOfReach("points"); });
            return;
        }
        const auto apart = [](b2Vec2 left, b2Vec2 right) { return b2DistanceSquared(left, right) > B2_LINEAR_SLOP * B2_LINEAR_SLOP; };
        bool distinct = apart(_geometry.ghost1, chain.front()) && apart(chain.back(), _geometry.ghost2);
        for (size_t i = 1; i < count; ++i) {
            distinct = distinct && apart(chain[i - 1], chain[i]);
        }
        if (!distinct) {
            RefuseChain("points", [] { return Format("two neighbours of 'points' are closer than {} m", B2_LINEAR_SLOP); });
            return;
        }
        _geometry.kind = ColliderShapeKind::Chain;
        _geometry.loop = loop;
    }

    int32_t ColliderShapeBuilder::AddHull(Span<const b2Vec2> points, StringView field) {
        for (const b2Vec2 point : points) {
            if (!IsWithinReach(point, 0.0f)) {
                Refuse(field, [&] { return DescribeShapeOutOfReach(field); });
                return 0;
            }
        }
        const b2Hull hull = b2ComputeHull(points.data(), static_cast<int32_t>(points.size()));
        // Far from the origin of a body the rounding can leave a hull that Box2D would assert on
        if (hull.count < 3 || !b2ValidateHull(&hull)) {
            Refuse(field, [&] { return Format("'{}' gives no convex area that Box2D holds (points closer than {} m, or all on a line): no shape is made", field, B2_LINEAR_SLOP); });
            return 0;
        }
        _geometry.kind = ColliderShapeKind::Polygon;
        _geometry.polygon = b2MakePolygon(&hull, 0.0f);
        return hull.count;
    }

}  // namespace BECore
