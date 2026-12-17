#include "DemoSpinComponent.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Time/Time.h>
#include <Events/SceneEvents.h>
#include <Generated/DemoSpinComponent.gen.hpp>
#include <numbers>

namespace BECore::Demo {

    namespace {

        constexpr float kDegreesToRadians = std::numbers::pi_v<float> / 180.0f;
        constexpr Vec3 kUp{0.0f, 1.0f, 0.0f};

    }  // namespace

    void DemoSpinComponent::OnAttached() {
        _start.reset();
        SubscribeInScene<SceneEvents::SceneUpdateEvent, &DemoSpinComponent::OnUpdate>(this);
    }

    void DemoSpinComponent::OnUpdate(const SceneEvents::SceneUpdateEvent&) {
        const auto transform = GetNode().GetComponent<TransformComponent>();
        if (!transform) {
            return;
        }
        const double now = CoreManager::GetTime().GetTotalTime();
        if (!_start) {
            _start = Start{now, transform->GetRotation()};
        }

        const float seconds = static_cast<float>(now - _start->time);
        transform->SetRotation(_start->rotation * Quat::FromAxisAngle(kUp, _degreesPerSecond * seconds * kDegreesToRadians));
    }

}  // namespace BECore::Demo
