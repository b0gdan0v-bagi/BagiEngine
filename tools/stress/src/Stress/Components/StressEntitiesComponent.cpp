#include "StressEntitiesComponent.h"

#include <BECore/Animation/TweenManager.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/Components/QuadRendererComponent.h>
#include <BECore/Scene/NodeBox.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <Events/SceneEvents.h>
#include <Generated/StressEntitiesComponent.gen.hpp>
#include <Stress/StressContext.h>

namespace BECore::Stress {

    namespace {

        constexpr float kFullTurnDegrees = 360.0f;

        // The markers: a dot, and a longer thin bar on the turning nodes so that the turn can be seen
        constexpr Vec2 kDotSize{6.0f, 6.0f};
        constexpr Vec2 kBarSize{22.0f, 4.0f};
        constexpr Color kDotColor{120, 200, 255, 255};
        constexpr Color kBarColor{255, 160, 60, 255};

        bool Turns(uint32_t index) {
            return index % kSpinEvery == 0;
        }

        Vec2 MarkerSize(uint32_t index) {
            return Turns(index) ? kBarSize : kDotSize;
        }

        /// The box has its top-left at the node's position and turns about its centre: the tween's circle is moved by half the size, so the
        /// centre of the marker is on the node's orbit
        EntityOrbit CenterOnOrbit(EntityOrbit orbit, Vec2 size) {
            orbit.centerX -= 0.5f * size.x;
            orbit.centerY -= 0.5f * size.y;
            return orbit;
        }

        IntrusivePtr<TransformComponent> AddMarker(SceneNode& node, uint32_t index) {
            const Vec2 size = MarkerSize(index);
            IntrusivePtr<TransformComponent> transform = AddNodeBox(node, {0.0f, 0.0f, size.x, size.y});
            IntrusivePtr<QuadRendererComponent> quad = New<QuadRendererComponent>();
            quad->_color = Turns(index) ? kBarColor : kDotColor;
            node.AddComponent(std::move(quad));
            return transform;
        }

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
        if (state.Version() != _builtVersion || _markers != _builtMarkers) {
            if (_markers != _builtMarkers) {
                Rebuild(0);  // a node is made with or without its marker; the other kind is dropped
            }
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

        _builtMarkers = _markers;
        _entities.reserve(target);
        while (_entities.size() < target) {
            Entity entity;
            entity.node = GetNode().AddChild(EntityNodeName());
            if (_builtMarkers) {
                entity.transform = AddMarker(*entity.node, static_cast<uint32_t>(_entities.size()));
            } else {
                entity.transform = New<TransformComponent>();
                entity.node->AddComponent(entity.transform);
            }
            _entities.push_back(std::move(entity));
            StartTween(static_cast<uint32_t>(_entities.size() - 1));
        }
    }

    void StressEntitiesComponent::StartTween(uint32_t index) {
        EntityOrbit orbit = OrbitOf(index, _view);
        if (_builtMarkers) {
            orbit = CenterOnOrbit(orbit, MarkerSize(index));
        }
        _entities[index].tween.Reset(
            CoreManager::GetTweens().Loop<float>(0.0f, 1.0f, {.duration = orbit.seconds, .ease = EaseType::Linear}, [transform = _entities[index].transform, orbit](const float& turn) {
                const OrbitPoint point = PointOn(orbit, turn);
                transform->SetPosition2D({point.x, point.y});
            }));
    }

}  // namespace BECore::Stress
