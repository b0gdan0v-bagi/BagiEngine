#include "DemoGemHopComponent.h"

#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <Demo/DemoNames.h>
#include <Events/InputEvents.h>
#include <Events/SceneEvents.h>
#include <Generated/DemoGemHopComponent.gen.hpp>

namespace BECore::Demo {

    namespace {

        constexpr int32_t kHopsToHome = 4;  // the hop that brings the node back counts as one

    }  // namespace

    void DemoGemHopComponent::OnAttached() {
        _home.reset();
        _hops = 0;
        SubscribeInScene<SceneEvents::SceneUpdateEvent, &DemoGemHopComponent::OnUpdate>(this);
        SubscribeInScene<InputEvents::ActionEvent, &DemoGemHopComponent::OnAction>(this);
    }

    void DemoGemHopComponent::OnUpdate(const SceneEvents::SceneUpdateEvent&) {
        if (_home) {
            return;
        }
        if (const auto place = GetNode().GetComponent<TransformComponent>()) {
            _home = place->GetPosition().y;
        }
    }

    void DemoGemHopComponent::OnAction(const InputEvents::ActionEvent& e) {
        if (!_home || e.action != DemoNames::burstAction) {
            return;
        }
        if (const auto place = GetNode().GetComponent<TransformComponent>()) {
            _hops = (_hops + 1) % kHopsToHome;
            Vec3 position = place->GetPosition();
            position.y = *_home - _rise * static_cast<float>(_hops);
            place->SetPosition(position);
        }
    }

}  // namespace BECore::Demo
