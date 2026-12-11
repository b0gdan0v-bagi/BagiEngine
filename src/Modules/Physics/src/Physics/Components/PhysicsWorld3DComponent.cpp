#include "PhysicsWorld3DComponent.h"

#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/Scene.h>
#include <Events/SceneEvents.h>
#include <Generated/PhysicsWorld3DComponent.gen.hpp>
#include <Physics/Components/PhysicsWorld2DComponent.h>
#include <Physics/Internal/PhysicsRules.h>
#include <Physics/Internal/PhysicsWorld2DState.h>
#include <Physics/Jolt/PhysicsWorld3DState.h>
#include <Physics/PhysicsSimulation.h>
#include <Physics/PhysicsWorld2D.h>
#include <Physics/PhysicsWorld3D.h>

namespace BECore {

    void PhysicsWorld3DComponent::OnAttached() {
        if (Scene* const scene = GetNode().TryGetScene()) {
            _world = &scene->GetOrMakeSystem<PhysicsWorld3D>();
            _world->AddWorld(*this, {});
            SubscribeInScene<SceneEvents::SceneSimulationEvent, &PhysicsWorld3DComponent::OnSimulation>(this);
        }
    }

    void PhysicsWorld3DComponent::OnDetached() {
        if (_world != nullptr) {
            _world->RemoveWorld(*this, {});
            _world = nullptr;
        }
    }

    void PhysicsWorld3DComponent::ReportProblems(const SceneNode& node, ComponentProblems& problems) const {
        static_cast<void>(CheckWorld3DValues(*this, problems));
        const Scene* const scene = node.TryGetScene();
        if (scene == nullptr) {
            return;
        }
        const PhysicsWorld3D* const world = scene->FindSystem<PhysicsWorld3D>();
        if (world != nullptr && !world->GetState().worlds.empty() && world->GetState().worlds.front() != this) {
            const String first = PhysicsNodePath(world->GetState().worlds.front()->GetNode());
            problems.Add(ContentSeverity::Error, {}, Format("the scene has a PhysicsWorld3DComponent already, on the node '{}', so this one does nothing", first));
        }
        const PhysicsWorld2D* const world2D = scene->FindSystem<PhysicsWorld2D>();
        if (world2D != nullptr && !world2D->GetState().worlds.empty()) {
            const String other = PhysicsNodePath(world2D->GetState().worlds.front()->GetNode());
            problems.Add(ContentSeverity::Error, {}, Format("the scene has a PhysicsWorld2DComponent, on the node '{}': a scene is simulated in 2D or in 3D, so this one does nothing", other));
        }
    }

    bool PhysicsWorld3DComponent::StepOnce(float deltaTime, PassKey<PhysicsSimulation>) {
        return _world != nullptr && _world->Step(*this, deltaTime, {});
    }

    void PhysicsWorld3DComponent::OnSimulation(const SceneEvents::SceneSimulationEvent& event) {
        if (!PhysicsSimulation::GetInstance().IsPaused()) {
            _world->Step(*this, event.deltaTime, {});
        }
    }

    void PhysicsWorld3DComponent::Apply() {
        if (_world != nullptr) {
            _world->ApplySettings(*this, {});
        }
    }

}  // namespace BECore
