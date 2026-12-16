#include "DemoOrbitComponent.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Math/Quat.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Time/Time.h>
#include <Events/SceneEvents.h>
#include <Generated/DemoOrbitComponent.gen.hpp>
#include <cmath>
#include <numbers>

namespace BECore::Demo {

    namespace {

        constexpr float kDegreesToRadians = std::numbers::pi_v<float> / 180.0f;
        constexpr Vec3 kUp{0.0f, 1.0f, 0.0f};
        constexpr Vec3 kRight{1.0f, 0.0f, 0.0f};

    }  // namespace

    void DemoOrbitComponent::OnAttached() {
        _begin.reset();
        SubscribeInScene<SceneEvents::SceneUpdateEvent, &DemoOrbitComponent::OnUpdate>(this);
    }

    void DemoOrbitComponent::OnUpdate(const SceneEvents::SceneUpdateEvent&) {
        const auto transform = GetNode().GetComponent<TransformComponent>();
        if (!transform) {
            return;
        }
        const double now = CoreManager::GetTime().GetTotalTime();
        if (!_begin) {
            _begin = now;
        }

        const float seconds = static_cast<float>(now - *_begin);
        const float yaw = (_startDegrees + _degreesPerSecond * seconds) * kDegreesToRadians;
        const float pitchDown = std::atan2(_height, _radius);
        transform->SetPosition(_target + Vec3{_radius * std::sin(yaw), _height, _radius * std::cos(yaw)});
        transform->SetRotation(Quat::FromAxisAngle(kUp, yaw) * Quat::FromAxisAngle(kRight, -pitchDown));
    }

}  // namespace BECore::Demo
