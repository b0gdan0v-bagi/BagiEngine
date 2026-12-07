#include "PhysicsSimulation.h"

#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Time/Time.h>
#include <Generated/PhysicsSimulation.gen.hpp>
#include <Physics/Components/PhysicsWorld2DComponent.h>
#include <Physics/Internal/PhysicsWorld2DState.h>
#include <Physics/PhysicsWorld2D.h>
#include <box2d/box2d.h>

namespace BECore {

    namespace {

        /// Null without an active scene, or with one that never had a physics component
        const PhysicsWorld2D* FindActivePhysics() {
            const SceneManager* const scenes = CoreManager::FindSceneManager();
            const Scene* const scene = scenes != nullptr ? scenes->GetActiveScene() : nullptr;
            return scene != nullptr ? scene->FindSystem<PhysicsWorld2D>() : nullptr;
        }

        /// The component a simulation pass of the active scene would step, or null
        PhysicsWorld2DComponent* FindSteppedWorld() {
            const PhysicsWorld2D* const physics = FindActivePhysics();
            if (physics == nullptr || physics->GetState().worlds.empty()) {
                return nullptr;
            }
            PhysicsWorld2DComponent* const running = physics->GetState().worlds.front();
            return running->IsEnabled() ? running : nullptr;
        }

    }  // namespace

    std::expected<void, PhysicsStepRefusal> PhysicsSimulation::CheckStep() const {
        // While the scenes are edited a step would move what was authored, outside the undo history
        if (CoreManager::GetPlaySession().IsEditing()) {
            return std::unexpected(PhysicsStepRefusal::NotPlaying);
        }
        if (!_paused) {
            return std::unexpected(PhysicsStepRefusal::NotPaused);
        }
        if (FindSteppedWorld() == nullptr) {
            return std::unexpected(PhysicsStepRefusal::NoWorld);
        }
        return {};
    }

    std::expected<void, PhysicsStepRefusal> PhysicsSimulation::StepOnce() {
        const std::expected<void, PhysicsStepRefusal> allowed = CheckStep();
        if (!allowed) {
            return allowed;
        }
        // A handler of a contact may remove the component, so nothing of it is read after the call
        if (!FindSteppedWorld()->StepOnce(CoreManager::GetTime().GetFixedDeltaTime(), {})) {
            return std::unexpected(PhysicsStepRefusal::NoWorld);
        }
        return {};
    }

    PhysicsSimulationReport PhysicsSimulation::MakeReport() const {
        PhysicsSimulationReport report;
        report.paused = _paused;
        const PhysicsWorld2D* const physics = FindActivePhysics();
        if (physics == nullptr || !physics->IsBuilt()) {
            return report;
        }
        const b2WorldId world = physics->GetState().world;
        const b2Counters counters = b2World_GetCounters(world);
        report.built = true;
        report.awakeBodies = b2World_GetAwakeBodyCount(world);
        report.bodies = counters.bodyCount;
        report.contacts = counters.contactCount;
        report.stepMs = b2World_GetProfile(world).step;
        report.steps = physics->GetStepCount();
        return report;
    }

}  // namespace BECore
