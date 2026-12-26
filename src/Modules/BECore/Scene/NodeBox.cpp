#include "NodeBox.h"

#include <BECore/Scene/SceneNode.h>

namespace BECore {

    NodeBox::NodeBox(const Rect& upright, float rotationDegrees, Vec2 pivot)
        : _size(upright.w, upright.h), _upright(upright), _boxToScene(MakeBoxMap({upright.x, upright.y}, rotationDegrees, {pivot.x * upright.w, pivot.y * upright.h})) {}

    NodeBox::Corners NodeBox::GetCorners() const {
        return {_boxToScene.TransformPoint({0.0f, 0.0f}), _boxToScene.TransformPoint({_size.x, 0.0f}), _boxToScene.TransformPoint(_size), _boxToScene.TransformPoint({0.0f, _size.y})};
    }

    Rect NodeBox::GetBounds() const {
        const Corners corners = GetCorners();
        Vec2 low = corners[0];
        Vec2 high = corners[0];
        for (const Vec2& corner : corners) {
            low = {std::min(low.x, corner.x), std::min(low.y, corner.y)};
            high = {std::max(high.x, corner.x), std::max(high.y, corner.y)};
        }
        return {low.x, low.y, high.x - low.x, high.y - low.y};
    }

    Optional<NodeBox::Unturned> NodeBox::Unturn(Vec2 scenePoint) const {
        if (IsUpright()) {
            return Unturned{_upright, scenePoint};
        }
        const Optional<Affine2D> sceneToBox = GetSceneToBox();
        if (!sceneToBox) {
            return std::nullopt;
        }
        return Unturned{{0.0f, 0.0f, _size.x, _size.y}, sceneToBox->TransformPoint(scenePoint)};
    }

    const TransformComponent* FindTransformAbove(const SceneNode& node) {
        for (const SceneNode* above = node.GetParent(); above != nullptr; above = above->GetParent()) {
            if (const TransformComponent* const transform = above->FindTransform()) {
                return transform;
            }
        }
        return nullptr;
    }

    Optional<NodeBox> FindNodeBox(const SceneNode& node) {
        const TransformComponent* const transform = node.FindTransform();
        if (transform == nullptr) {
            return std::nullopt;
        }
        const RectComponent* const rect = node.FindRect();
        const NodeBoxValues values = ReadNodeBox(*transform, rect);
        return NodeBox(rect != nullptr ? rect->GetSize() : Vec2{}, values.rect, transform->GetWorld2D(rect));
    }

    IntrusivePtr<TransformComponent> AddNodeBox(SceneNode& node, const Rect& rect) {
        auto transform = node.GetComponent<TransformComponent>();
        const bool addTransform = !transform;
        if (addTransform) {
            transform = New<TransformComponent>();
        }
        auto box = node.GetComponent<RectComponent>();
        const bool addRect = !box;
        if (addRect) {
            box = New<RectComponent>();
        }
        transform->SetPosition2D({rect.x, rect.y});
        box->SetSize({rect.w, rect.h});
        // After the values: a component attached later reads the box in its OnAttached()
        if (addTransform) {
            node.AddComponent(transform);
        }
        if (addRect) {
            node.AddComponent(box);
        }
        return transform;
    }

    Optional<Vec2> GetNodeSize(const SceneNode& node) {
        if (node.FindTransform() == nullptr) {
            return std::nullopt;
        }
        const RectComponent* const rect = node.FindRect();
        return rect != nullptr ? rect->GetSize() : Vec2{};
    }

    bool SetNodeSize(SceneNode& node, Vec2 size) {
        RectComponent* const rect = node.FindRect();
        if (node.FindTransform() == nullptr || rect == nullptr) {
            return false;
        }
        rect->SetSize(size);
        return true;
    }

    Optional<Vec2> GetNodePivot(const SceneNode& node) {
        if (node.FindTransform() == nullptr) {
            return std::nullopt;
        }
        const RectComponent* const rect = node.FindRect();
        return rect != nullptr ? rect->GetPivot() : Vec2{};
    }

    bool SetNodePivot(SceneNode& node, Vec2 pivot) {
        RectComponent* const rect = node.FindRect();
        if (node.FindTransform() == nullptr || rect == nullptr) {
            return false;
        }
        rect->SetPivot(pivot);
        return true;
    }

}  // namespace BECore
