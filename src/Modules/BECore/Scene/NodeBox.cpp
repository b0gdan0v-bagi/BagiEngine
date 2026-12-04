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
        const auto transform = node.GetComponent<TransformComponent>();
        if (!transform) {
            return std::nullopt;
        }
        return NodeBox({transform->_x, transform->_y, transform->_width, transform->_height}, transform->_rotation, {transform->_pivotX, transform->_pivotY});
    }

    IntrusivePtr<TransformComponent> AddNodeBox(SceneNode& node, const Rect& rect) {
        auto transform = node.GetComponent<TransformComponent>();
        const bool added = !transform;
        if (added) {
            transform = New<TransformComponent>();
        }
        transform->SetPosition2D({rect.x, rect.y});
        transform->_width = rect.w;
        transform->_height = rect.h;
        if (added) {
            node.AddComponent(transform);
        }
        return transform;
    }

    Optional<Vec2> GetNodeSize(const SceneNode& node) {
        const auto transform = node.GetComponent<TransformComponent>();
        if (!transform) {
            return std::nullopt;
        }
        return Vec2{transform->_width, transform->_height};
    }

    bool SetNodeSize(SceneNode& node, Vec2 size) {
        const auto transform = node.GetComponent<TransformComponent>();
        if (!transform) {
            return false;
        }
        transform->_width = size.x;
        transform->_height = size.y;
        return true;
    }

    Optional<Vec2> GetNodePivot(const SceneNode& node) {
        const auto transform = node.GetComponent<TransformComponent>();
        if (!transform) {
            return std::nullopt;
        }
        return Vec2{transform->_pivotX, transform->_pivotY};
    }

    bool SetNodePivot(SceneNode& node, Vec2 pivot) {
        const auto transform = node.GetComponent<TransformComponent>();
        if (!transform) {
            return false;
        }
        transform->_pivotX = pivot.x;
        transform->_pivotY = pivot.y;
        return true;
    }

}  // namespace BECore
