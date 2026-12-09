#include "StressEntitiesComponent.h"

#include <BECore/Animation/TweenManager.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <Events/SceneEvents.h>
#include <Generated/StressEntitiesComponent.gen.hpp>
#include <Stress/StressContext.h>

namespace BECore::Stress {

    namespace {

        constexpr float kFullTurnDegrees = 360.0f;

        /// The one name of every node: a name is a PoolString, so a million nodes share it
        PoolString EntityNodeName() {
            return "Entity"_intern;
        }

    }  // namespace

    void StressEntitiesComponent::OnAttached() {
        SubscribeInScene<SceneEvents::SceneUpdateEvent, &StressEntitiesComponent::OnUpdate>(this);
    }

    void StressEntitiesComponent::Release() {
        Rebuild(0);
        _builtVersion = 0;
    }

    void StressEntitiesComponent::OnUpdate(const SceneEvents::SceneUpdateEvent& event) {
        const StressContext* const context = FindStressContext(GetScene());
        if (context == nullptr) {
            return;
        }
        const StressState& state = context->GetState();
        if (state.Version() != _builtVersion) {
            _builtVersion = state.Version();
            Rebuild(state.GetCount());
        }

        const float step = kSpinDegreesPerSecond * event.deltaTime;
        for (size_t i = 0; i < _entities.size(); i += kSpinEvery) {
            float rotation = _entities[i].transform->GetRotationDegrees() + step;
            if (rotation >= kFullTurnDegrees) {
                rotation -= kFullTurnDegrees;
            }
            _entities[i].transform->SetRotationDegrees(rotation);
        }
    }

    void StressEntitiesComponent::Rebuild(uint32_t count) {
        _view = FieldView{GetScene().GetViewWidth(), GetScene().GetViewHeight()};
        const size_t target = count;

        // Shrink from the tail: the tween goes first, its setter writes a transform that the node is about to lose (rule 8)
        while (_entities.size() > target) {
            _entities.back().tween.Reset();
            GetNode().RemoveChild(_entities.back().node.Get());
            _entities.pop_back();
        }

        _entities.reserve(target);
        while (_entities.size() < target) {
            Entity entity;
            entity.node = GetNode().AddChild(EntityNodeName());
            entity.transform = New<TransformComponent>();
            entity.node->AddComponent(entity.transform);
            _entities.push_back(std::move(entity));
            StartTween(static_cast<uint32_t>(_entities.size() - 1));
        }
    }

    void StressEntitiesComponent::StartTween(uint32_t index) {
        const EntityOrbit orbit = OrbitOf(index, _view);
        _entities[index].tween.Reset(
            CoreManager::GetTweens().Loop<float>(0.0f, 1.0f, {.duration = orbit.seconds, .ease = EaseType::Linear}, [transform = _entities[index].transform, orbit](const float& turn) {
                const OrbitPoint point = PointOn(orbit, turn);
                transform->SetPosition2D({point.x, point.y});
            }));
    }

}  // namespace BECore::Stress
