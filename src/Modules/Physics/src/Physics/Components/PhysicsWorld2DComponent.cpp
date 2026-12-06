#include "PhysicsWorld2DComponent.h"

#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/Scene.h>
#include <Events/SceneEvents.h>
#include <Generated/PhysicsWorld2DComponent.gen.hpp>
#include <Physics/Internal/PhysicsRules.h>
#include <Physics/Internal/PhysicsWorld2DState.h>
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

    void PhysicsWorld2DComponent::ReportProblems(const SceneNode& node, ComponentProblems& problems) const {
        static_cast<void>(CheckWorldValues(*this, problems));
        const Scene* const scene = node.TryGetScene();
        const PhysicsWorld2D* const world = scene != nullptr ? scene->FindSystem<PhysicsWorld2D>() : nullptr;
        if (world != nullptr && !world->GetState().worlds.empty() && world->GetState().worlds.front() != this) {
            const String first = PhysicsNodePath(world->GetState().worlds.front()->GetNode());
            problems.Add(ContentSeverity::Error, {}, Format("the scene has a PhysicsWorld2DComponent already, on the node '{}', so this one does nothing", first));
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
