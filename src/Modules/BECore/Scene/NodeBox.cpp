#include "NodeBox.h"

#include <BECore/Scene/SceneNode.h>
#include <numbers>

namespace BECore {

    namespace {

        constexpr float kDegreesToRadians = std::numbers::pi_v<float> / 180.0f;

    }  // namespace

    NodeBox::NodeBox(const Rect& upright, float rotationDegrees, Vec2 pivot) : _upright(upright), _boxToScene(Affine2D::Translation({upright.x, upright.y})) {
        // Nearly every node has no turn: its map stays exact and costs no sine
        if (rotationDegrees != 0.0f) {
            const Vec2 center{upright.x + pivot.x * upright.w, upright.y + pivot.y * upright.h};
            _boxToScene = Affine2D::RotationAbout(center, rotationDegrees * kDegreesToRadians) * _boxToScene;
        }
    }

    NodeBox::Corners NodeBox::GetCorners() const {
        return {_boxToScene.TransformPoint({0.0f, 0.0f}), _boxToScene.TransformPoint({_upright.w, 0.0f}), _boxToScene.TransformPoint({_upright.w, _upright.h}),
                _boxToScene.TransformPoint({0.0f, _upright.h})};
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
        return Unturned{{0.0f, 0.0f, _upright.w, _upright.h}, sceneToBox->TransformPoint(scenePoint)};
    }

    Optional<NodeBox> FindNodeBox(const SceneNode& node) {
        const TransformComponent* const transform = node.FindTransform();
        if (transform == nullptr) {
            return std::nullopt;
        }
        const NodeBoxValues values = ReadNodeBox(*transform, node.FindRect());
        return NodeBox(values.rect, values.rotationDegrees, values.pivot);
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
            if (!addTransform) {
                box->SetPivot({transform->_pivotX, transform->_pivotY});
            }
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
        const TransformComponent* const transform = node.FindTransform();
        if (transform == nullptr) {
            return std::nullopt;
        }
        const NodeBoxValues values = ReadNodeBox(*transform, node.FindRect());
        return Vec2{values.rect.w, values.rect.h};
    }

    bool SetNodeSize(SceneNode& node, Vec2 size) {
        TransformComponent* const transform = node.FindTransform();
        if (transform == nullptr) {
            return false;
        }
        if (RectComponent* const rect = node.FindRect()) {
            rect->SetSize(size);
        } else {
            transform->_width = size.x;
            transform->_height = size.y;
        }
        return true;
    }

    Optional<Vec2> GetNodePivot(const SceneNode& node) {
        const TransformComponent* const transform = node.FindTransform();
        if (transform == nullptr) {
            return std::nullopt;
        }
        return ReadNodeBox(*transform, node.FindRect()).pivot;
    }

    bool SetNodePivot(SceneNode& node, Vec2 pivot) {
        TransformComponent* const transform = node.FindTransform();
        if (transform == nullptr) {
            return false;
        }
        if (RectComponent* const rect = node.FindRect()) {
            rect->SetPivot(pivot);
        } else {
            transform->_pivotX = pivot.x;
            transform->_pivotY = pivot.y;
        }
        return true;
    }

}  // namespace BECore
