#include "PhysicsWorld2DComponent.h"

#include <BECore/Scene/Scene.h>
#include <Events/SceneEvents.h>
#include <Generated/PhysicsWorld2DComponent.gen.hpp>
#include <Physics/PhysicsWorld2D.h>

namespace BECore {

    void PhysicsWorld2DComponent::OnAttached() {
        if (Scene* const scene = GetNode().TryGetScene()) {
            _world = &scene->GetOrMakeSystem<PhysicsWorld2D>();
            _world->AddWorld(*this, {});
            SubscribeInScene<SceneEvents::SceneSimulationEvent, &PhysicsWorld2DComponent::OnSimulation>(this);
        }
    }

    void PhysicsWorld2DComponent::OnDetached() {
        if (_world != nullptr) {
            _world->RemoveWorld(*this, {});
            _world = nullptr;
        }
    }

    void PhysicsWorld2DComponent::OnSimulation(const SceneEvents::SceneSimulationEvent& event) {
        _world->Step(*this, event.deltaTime, {});
    }

    void PhysicsWorld2DComponent::Apply() {
        if (_world != nullptr) {
            _world->ApplySettings(*this, {});
        }
    }

}  // namespace BECore
