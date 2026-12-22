#include "Camera2DComponent.h"

#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneCamera2DSystem.h>
#include <Generated/Camera2DComponent.gen.hpp>
#include <cmath>

namespace BECore {

    namespace {

        /// Where the position of @p node stands in the scene: its own turn and scale do not move it
        Vec2 ScenePositionOf(const SceneNode& node, const TransformComponent& transform) {
            for (const SceneNode* parent = node.GetParent(); parent != nullptr; parent = parent->GetParent()) {
                if (const TransformComponent* const above = parent->FindTransform()) {
                    return above->GetWorld2D().TransformPoint(transform.GetPosition2D());
                }
            }
            return transform.GetPosition2D();
        }

    }  // namespace

    void Camera2DComponent::OnAttached() {
        if (Scene* const scene = GetNode().TryGetScene()) {
            _system = &scene->GetOrMakeSystem<SceneCamera2DSystem>();
            _system->AddCamera(*this, {});
        }
    }

    void Camera2DComponent::OnDetached() {
        if (_system != nullptr) {
            _system->RemoveCamera(*this, {});
            _system = nullptr;
        }
    }

    Optional<ViewTransform> Camera2DComponent::MakeViewTransform(Vec2 viewSize) const {
        const SceneNode* const node = TryGetNode();
        const TransformComponent* const transform = node != nullptr ? node->FindTransform() : nullptr;
        if (transform == nullptr) {
            return {};
        }
        const Vec2 position = ScenePositionOf(*node, *transform);
        if (!std::isfinite(position.x) || !std::isfinite(position.y)) {
            return {};
        }
        const float zoom = std::isfinite(_zoom) && _zoom > 0.0f ? std::clamp(_zoom, kMinZoom, kMaxZoom) : 1.0f;
        return ViewTransform::Camera(position.x, position.y, zoom, viewSize.x, viewSize.y);
    }

}  // namespace BECore
