#include "TransformComponent.h"

#include <BECore/Scene/Components/RectComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <Generated/TransformComponent.gen.hpp>
#include <numbers>

namespace BECore {

    namespace {

        constexpr float kDegreesToRadians = std::numbers::pi_v<float> / 180.0f;

        /// The transform of the nearest node above @p node that has one, or null
        const TransformComponent* FindParentTransform(const SceneNode& node) {
            for (const SceneNode* above = node.GetParent(); above != nullptr; above = above->GetParent()) {
                if (const TransformComponent* const transform = above->FindTransform()) {
                    return transform;
                }
            }
            return nullptr;
        }

        /// The pivot of the turn of @p node in its box space: the corner for no node and for one without a rect
        Vec2 PivotInBox(const SceneNode* node) {
            const RectComponent* const rect = node != nullptr ? node->FindRect() : nullptr;
            if (rect == nullptr) {
                return {};
            }
            const Vec2 size = rect->GetSize();
            const Vec2 pivot = rect->GetPivot();
            return {pivot.x * size.x, pivot.y * size.y};
        }

    }  // namespace

    Affine2D MakeBoxMap(Vec2 corner, float rotationDegrees, Vec2 pivot) {
        const Affine2D moved = Affine2D::Translation(corner);
        // Nearly every box has no turn: its map stays exact and costs no sine
        if (rotationDegrees == 0.0f) {
            return moved;
        }
        return Affine2D::RotationAbout(corner + pivot, rotationDegrees * kDegreesToRadians) * moved;
    }

    Affine2D TransformComponent::GetWorld2D() const {
        const TransformPlacement world = GetWorldPlacement();
        if (_mapStale) {
            _worldMap = MakeBoxMap(world.corner, world.rotationDegrees, PivotInBox(TryGetNode()));
            _mapStale = _worldStale;
        }
        return _worldMap;
    }

    void TransformComponent::InvalidateWorld() {
        // Below a stale one all is stale already
        if (_worldStale) {
            return;
        }
        _worldStale = true;
        if (SceneNode* const node = TryGetNode()) {
            node->InvalidateWorldsBelow();
        }
    }

    void TransformComponent::ResolveWorld() const {
        const SceneNode* const node = TryGetNode();
        const TransformComponent* const parent = node != nullptr ? FindParentTransform(*node) : nullptr;
        const Vec2 local{_x, _y};
        // With no parent the numbers are the node's own, with no arithmetic on them
        _world = {local, _rotation};
        if (parent != nullptr) {
            const TransformPlacement above = parent->GetWorldPlacement();
            if (above.rotationDegrees == 0.0f) {
                _world.corner = above.corner + local;
            } else {
                // The pivot goes where the parent takes it, and the box stands around it whatever its own turn
                const Vec2 pivot = PivotInBox(node);
                _world = {parent->GetWorld2D().TransformPoint(local + pivot) - pivot, above.rotationDegrees + _rotation};
            }
        }
        _mapStale = true;
        Scene* const scene = TryGetScene();
        // Kept only where every later change reaches it: in a scene, below a transform that is kept itself
        _worldStale = scene == nullptr || (parent != nullptr && parent->_worldStale);
        if (scene != nullptr) {
            scene->WorldResolved({});
        }
    }

}  // namespace BECore
