#include "StressCubeComponent.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Math/Quat.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Time/Time.h>
#include <Events/SceneEvents.h>
#include <Generated/StressCubeComponent.gen.hpp>
#include <Stress/StressContext.h>
#include <cmath>
#include <numbers>

namespace BECore::Stress {

    namespace {

        constexpr float kTiltRadians = 0.5f;  // towards the camera, so that the top shows too
        constexpr double kTurnRadiansPerSecond = 0.8;
        constexpr double kFullTurnRadians = 2.0 * std::numbers::pi;

        /// The cube @p seconds of game time after the start
        Quat CubeRotation(double seconds) {
            // Cut to one turn in double: a float of the whole angle would move in steps after hours of play
            const float angle = static_cast<float>(std::fmod(seconds * kTurnRadiansPerSecond, kFullTurnRadians));
            return Quat::FromAxisAngle({1.0f, 0.0f, 0.0f}, kTiltRadians) * Quat::FromAxisAngle({0.0f, 1.0f, 0.0f}, angle);
        }

    }  // namespace

    void StressCubeComponent::OnAttached() {
        SubscribeInScene<SceneEvents::SceneUpdateEvent, &StressCubeComponent::OnUpdate>(this);
    }

    void StressCubeComponent::OnUpdate(const SceneEvents::SceneUpdateEvent& /*event*/) {
        if (FindStressContext(GetScene()) == nullptr) {
            return;
        }
        if (TransformComponent* const transform = GetNode().FindTransform()) {
            transform->SetRotation(CubeRotation(CoreManager::GetTime().GetTotalTime()));
        }
    }

}  // namespace BECore::Stress
