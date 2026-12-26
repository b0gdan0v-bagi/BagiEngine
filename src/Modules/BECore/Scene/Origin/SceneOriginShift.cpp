// The origin of a Scene: who it follows, when it moves and the walk that moves everything (Scene/Origin/CLAUDE.md)

#include <BECore/Math/Mat4.h>
#include <BECore/Profiler/Profiler.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/NodeBox.h>
#include <BECore/Scene/Origin/OriginShift.h>
#include <BECore/Scene/Origin/OriginShiftComponent.h>
#include <BECore/Scene/Scene.h>
#include <Events/SceneEvents.h>
#include <cmath>

namespace BECore {

    namespace {

        /// Whether something spatial is on @p node or below it; @p laidOut is set when the walk met something laid out on the screen
        bool HasSpatial(const SceneNode& node, bool& laidOut) {
            for (const auto& component : node.GetComponents()) {
                if (component->IsSpatial()) {
                    return true;
                }
                laidOut = laidOut || component->KeepsPlaceOnOriginShift();
            }
            return eastl::any_of(node.GetChildren().begin(), node.GetChildren().end(), [&laidOut](const auto& child) { return HasSpatial(*child, laidOut); });
        }

        /// Whether the numbers of @p node are screen layout: what is below it follows its transform, so something spatial there makes them a place again
        bool KeepsPlace(const SceneNode& node) {
            bool laidOut = false;
            return !HasSpatial(node, laidOut) && laidOut;
        }

        /// Moves the transforms that have none above them; all the others follow
        void MoveTopTransforms(SceneNode& node, const Vec3& offset) {
            if (TransformComponent* const transform = node.FindTransform()) {
                if (!KeepsPlace(node)) {
                    transform->SetPosition(transform->GetPosition() - offset);
                }
                return;
            }
            for (const auto& child : node.GetChildren()) {
                MoveTopTransforms(*child, offset);
            }
        }

        void TellComponents(SceneNode& node, const OriginShift& shift) {
            for (const auto& component : node.GetComponents()) {
                component->OnOriginShift(shift);
            }
            for (const auto& child : node.GetChildren()) {
                TellComponents(*child, shift);
            }
        }

    }  // namespace

    void SceneSystem::OnOriginShift(const OriginShift& shift) {
        LOG_ERROR("A scene system does not override SceneSystem::OnOriginShift(): what it keeps in scene positions did not move with the origin shift by ({}, {}, {})", shift.offset.x, shift.offset.y,
                  shift.offset.z);
    }

    void Scene::AddOriginFocus(const OriginShiftComponent& component, PassKey<OriginShiftComponent>) {
        _originFocuses.push_back(&component);
    }

    void Scene::RemoveOriginFocus(const OriginShiftComponent& component, PassKey<OriginShiftComponent>) {
        _originFocuses.erase(eastl::remove(_originFocuses.begin(), _originFocuses.end(), &component), _originFocuses.end());
    }

    void Scene::ShiftOriginWhenFar() {
        const auto focus = eastl::find_if(_originFocuses.begin(), _originFocuses.end(), [](const OriginShiftComponent* component) { return component->IsEnabled(); });
        if (focus == _originFocuses.end()) {
            return;
        }
        const float distance = (*focus)->GetShiftDistance();
        const SceneNode& node = (*focus)->GetNode();
        const TransformComponent* transform = node.FindTransform();
        if (transform == nullptr) {
            transform = FindTransformAbove(node);
        }
        if (transform == nullptr || !(distance > 0.0f)) {
            return;
        }
        const Vec4 position = transform->GetWorldMatrix().Column(3);
        const float away = std::hypot(position.x, position.z);
        if (!(away > distance) || !std::isfinite(away)) {
            return;
        }

        const TransformComponent* top = transform;
        while (const TransformComponent* const above = FindTransformAbove(top->GetNode())) {
            top = above;
        }
        // A focus that would not move stays far, and every frame would move the origin once more
        if (KeepsPlace(top->GetNode())) {
            return;
        }

        // A power of two not above the distance: the subtraction is exact near the focus, what repeats with such a period keeps its phase, and the focus
        // ends within the distance, so it does not shift back and forth
        const float step = std::ldexp(1.0f, eastl::max(std::ilogb(distance), 0));
        const Vec3 offset{std::round(position.x / step) * step, 0.0f, std::round(position.z / step) * step};
        if (offset != Vec3{}) {
            ShiftOrigin(offset);
        }
    }

    void Scene::ShiftOrigin(const Vec3& offset) {
        BE_PROFILE_SCOPE("Scene::ShiftOrigin");
        const OriginShift shift{offset, ToPlace(offset)};
        // By index in both passes: a hook may make a system
        for (size_t i = 0; i < _systems.size(); ++i) {
            _systems[i].system->BeforeOriginShift(shift);
        }
        _origin = shift.origin;
        MoveTopTransforms(*_rootNode, offset);
        TellComponents(*_rootNode, shift);
        for (size_t i = 0; i < _systems.size(); ++i) {
            _systems[i].system->OnOriginShift(shift);
        }
        SceneEvents::SceneOriginShiftedEvent::Emit(this, offset);
    }

}  // namespace BECore
