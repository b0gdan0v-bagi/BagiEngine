#include "DemoShapeComponent.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Scene/NodeBox.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodePath.h>
#include <EASTL/algorithm.h>
#include <Generated/DemoShapeComponent.gen.hpp>
#include <Physics/Components/CapsuleColliderComponent.h>
#include <Physics/Components/Chain2DColliderComponent.h>
#include <Physics/Components/DistanceJointComponent.h>
#include <Physics/Components/Polygon2DColliderComponent.h>
#include <cmath>
#include <numbers>

namespace BECore::Demo {

    namespace {

        constexpr int kArcSegments = 12;  // of each round end of a capsule
        constexpr float kLineWidth = 6.0f;
        constexpr float kHalf = 0.5f;
        // What the physics makes a polygon of (Polygon2DColliderComponent)
        constexpr size_t kMinPolygonPoints = 3;
        constexpr size_t kMaxPolygonPoints = 8;

        /// The point of box space that lies @p offset from the centre of the box: how a collider's offset and a joint's anchor are measured
        Vec2 FromCentre(const NodeBox& box, Vec3 offset) {
            return box.GetSize() * kHalf + Vec2(offset.x, offset.y);
        }

        float Cross(Vec2 a, Vec2 b) {
            return a.x * b.y - a.y * b.x;
        }

        float SquaredLength(Vec2 a) {
            return a.x * a.x + a.y * a.y;
        }

    }  // namespace

    void DemoShapeComponent::OnDraw() {
        const SceneNode& node = GetNode();
        const Optional<NodeBox> box = FindNodeBox(node);
        if (!box) {
            return;
        }
        _vertices.clear();
        _indices.clear();
        if (const auto capsule = node.GetComponent<CapsuleColliderComponent>(); capsule && capsule->IsEnabled()) {
            AddCapsule(*box, *capsule);
        }
        if (const auto polygon = node.GetComponent<Polygon2DColliderComponent>(); polygon && polygon->IsEnabled()) {
            AddPolygon(*box, *polygon);
        }
        if (const auto chain = node.GetComponent<Chain2DColliderComponent>(); chain && chain->IsEnabled()) {
            AddChain(*box, *chain);
        }
        if (const auto joint = node.GetComponent<DistanceJointComponent>(); joint && joint->IsEnabled()) {
            AddRod(*joint);
        }
        if (!_indices.empty()) {
            CoreManager::GetRenderer()->DrawGeometry(nullptr, {_vertices.data(), _vertices.size()}, {_indices.data(), _indices.size()}, 0.0f, 0.0f);
        }
    }

    void DemoShapeComponent::AddCapsule(const NodeBox& box, const CapsuleColliderComponent& capsule) {
        const CapsuleAxis axis = capsule.GetAxis();
        const float radius = CapsuleColliderComponent::FitRadius(capsule.GetRadius(), axis, box.GetSize());
        if (radius <= 0.0f) {
            return;
        }
        const float height = CapsuleColliderComponent::FitHeight(capsule.GetHeight(), axis, box.GetSize());
        // A circle along Z and when the height is not above the two ends
        const float halfSegment = axis == CapsuleAxis::Z ? 0.0f : eastl::max(0.0f, height * kHalf - radius);
        const Vec2 along = axis == CapsuleAxis::X ? Vec2(1.0f, 0.0f) : Vec2(0.0f, 1.0f);
        const float alongAngle = axis == CapsuleAxis::X ? 0.0f : std::numbers::pi_v<float> * kHalf;
        const Vec2 centre = FromCentre(box, capsule.GetOffset());

        const size_t first = _vertices.size();
        // The end ahead along the axis, then the one behind, each a half turn about the end of the segment
        for (const float side : {1.0f, -1.0f}) {
            const Vec2 end = centre + along * (halfSegment * side);
            const float start = alongAngle - std::numbers::pi_v<float> * kHalf * side;
            for (int i = 0; i <= kArcSegments; ++i) {
                const float angle = start + std::numbers::pi_v<float> * static_cast<float>(i) / kArcSegments;
                AddVertex(box.GetBoxToScene().TransformPoint(end + Vec2(std::cos(angle), std::sin(angle)) * radius));
            }
        }
        FillFrom(first);
    }

    void DemoShapeComponent::AddPolygon(const NodeBox& box, const Polygon2DColliderComponent& polygon) {
        const Span<const Vec2> points = polygon.GetPoints();
        if (points.size() < kMinPolygonPoints || points.size() > kMaxPolygonPoints) {
            return;
        }
        size_t leftmost = 0;
        for (size_t i = 1; i < points.size(); ++i) {
            if (points[i].x < points[leftmost].x || (points[i].x == points[leftmost].x && points[i].y < points[leftmost].y)) {
                leftmost = i;
            }
        }
        const Vec2 centre = FromCentre(box, polygon.GetOffset());
        const size_t first = _vertices.size();
        // Around the hull: from a corner the next one is the point that has every other on one side of the way there
        size_t current = leftmost;
        for (size_t corner = 0; corner < points.size(); ++corner) {
            AddVertex(box.GetBoxToScene().TransformPoint(centre + points[current]));
            size_t next = (current + 1) % points.size();
            for (size_t i = 0; i < points.size(); ++i) {
                const float turn = Cross(points[next] - points[current], points[i] - points[current]);
                if (turn < 0.0f || (turn == 0.0f && SquaredLength(points[i] - points[current]) > SquaredLength(points[next] - points[current]))) {
                    next = i;
                }
            }
            current = next;
            if (current == leftmost) {
                break;
            }
        }
        FillFrom(first);
    }

    void DemoShapeComponent::AddChain(const NodeBox& box, const Chain2DColliderComponent& chain) {
        const Span<const Vec2> points = chain.GetPoints();
        if (points.size() < 2) {
            return;
        }
        const Vec2 centre = FromCentre(box, chain.GetOffset());
        const size_t segments = chain.IsLoop() ? points.size() : points.size() - 1;
        for (size_t i = 0; i < segments; ++i) {
            AddLine(box.GetBoxToScene().TransformPoint(centre + points[i]), box.GetBoxToScene().TransformPoint(centre + points[(i + 1) % points.size()]));
        }
    }

    void DemoShapeComponent::AddRod(const DistanceJointComponent& joint) {
        const Optional<Vec2> from = FindAnchor(joint.GetBodyA(), joint.GetAnchorA());
        const Optional<Vec2> to = FindAnchor(joint.GetBodyB(), joint.GetAnchorB());
        if (from && to) {
            AddLine(*from, *to);
        }
    }

    Optional<Vec2> DemoShapeComponent::FindAnchor(StringView path, Vec3 anchor) {
        const auto node = FindSceneNodeByPath(GetScene().GetRootNode(), path, _pathSegment);
        if (!node || *node == nullptr) {
            return {};
        }
        const Optional<NodeBox> box = FindNodeBox(**node);
        if (!box) {
            return {};
        }
        return box->GetBoxToScene().TransformPoint(FromCentre(*box, anchor));
    }

    void DemoShapeComponent::AddLine(Vec2 from, Vec2 to) {
        const Vec2 way = to - from;
        const float length = std::sqrt(SquaredLength(way));
        if (length <= 0.0f) {
            return;
        }
        // Half the width to the side, in scene units: the line is as thick however the node is scaled
        const Vec2 side = Vec2(-way.y, way.x) * (kLineWidth * kHalf / length);
        const size_t first = _vertices.size();
        AddVertex(from + side);
        AddVertex(to + side);
        AddVertex(to - side);
        AddVertex(from - side);
        FillFrom(first);
    }

    void DemoShapeComponent::AddVertex(Vec2 scenePoint) {
        _vertices.push_back({.x = scenePoint.x, .y = scenePoint.y, .color = _color});
    }

    void DemoShapeComponent::FillFrom(size_t first) {
        for (size_t i = first + 2; i < _vertices.size(); ++i) {
            _indices.push_back(static_cast<int>(first));
            _indices.push_back(static_cast<int>(i - 1));
            _indices.push_back(static_cast<int>(i));
        }
    }

}  // namespace BECore::Demo
