#include "PhysicsSimulation.h"

#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Time/Time.h>
#include <Generated/PhysicsSimulation.gen.hpp>
#include <Physics/Components/PhysicsWorld2DComponent.h>
#include <Physics/Components/PhysicsWorld3DComponent.h>
#include <Physics/Internal/PhysicsRules.h>
#include <Physics/Internal/PhysicsWorld2DState.h>
#include <Physics/Jolt/PhysicsWorld3DState.h>
#include <Physics/PhysicsWorld2D.h>
#include <Physics/PhysicsWorld3D.h>
#include <box2d/box2d.h>

namespace BECore {

    namespace {

        const Scene* FindActiveScene() {
            const SceneManager* const scenes = CoreManager::FindSceneManager();
            return scenes != nullptr ? scenes->GetActiveScene() : nullptr;
        }

        /// The component a simulation pass of the active scene would step, or null; the world it steps is the one FindWorldKind() says
        template <typename TWorld>
        auto FindSteppedWorld(const Scene& scene) {
            const TWorld* const physics = scene.FindSystem<TWorld>();
            auto* const running = physics != nullptr && !physics->GetState().worlds.empty() ? physics->GetState().worlds.front() : nullptr;
            return running != nullptr && running->IsEnabled() ? running : nullptr;
        }

        /// Whether a simulation pass of the active scene would step a world: the first world component of the scene that has any must be enabled
        bool HasSteppedWorld() {
            const Scene* const scene = FindActiveScene();
            switch (FindWorldKind(scene)) {
                case PhysicsWorldKind::None:
                    break;
                case PhysicsWorldKind::TwoD:
                    return FindSteppedWorld<PhysicsWorld2D>(*scene) != nullptr;
                case PhysicsWorldKind::ThreeD:
                    return FindSteppedWorld<PhysicsWorld3D>(*scene) != nullptr;
            }
            return false;
        }

        /// The report of the Box2D world of @p physics, which is built
        void ReportWorld2D(const PhysicsWorld2D& physics, PhysicsSimulationReport& report) {
            const b2WorldId world = physics.GetState().world;
            const b2Counters counters = b2World_GetCounters(world);
            report.built = true;
            report.awakeBodies = b2World_GetAwakeBodyCount(world);
            report.bodies = counters.bodyCount;
            report.contacts = counters.contactCount;
            report.stepMs = b2World_GetProfile(world).step;
            report.steps = physics.GetStepCount();
        }

        /// The report of the Jolt world of @p physics, which is built
        void ReportWorld3D(const PhysicsWorld3D& physics, PhysicsSimulationReport& report) {
            const PhysicsWorld3DState& state = physics.GetState();
            report.built = true;
            report.awakeBodies = static_cast<int32_t>(state.world.GetSystem().GetNumActiveBodies(JPH::EBodyType::RigidBody));
            report.bodies = static_cast<int32_t>(state.world.GetSystem().GetNumBodies());
            report.contacts = static_cast<int32_t>(state.touching.size());
            report.stepMs = state.stepMs;
            report.steps = physics.GetStepCount();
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
        if (!HasSteppedWorld()) {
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
        const Scene& scene = *FindActiveScene();
        const float deltaTime = CoreManager::GetTime().GetFixedDeltaTime();
        const bool stepped =
            FindWorldKind(&scene) == PhysicsWorldKind::ThreeD ? FindSteppedWorld<PhysicsWorld3D>(scene)->StepOnce(deltaTime, {}) : FindSteppedWorld<PhysicsWorld2D>(scene)->StepOnce(deltaTime, {});
        if (!stepped) {
            return std::unexpected(PhysicsStepRefusal::NoWorld);
        }
        return {};
    }

    PhysicsSimulationReport PhysicsSimulation::MakeReport() const {
        PhysicsSimulationReport report;
        report.paused = _paused;
        const Scene* const scene = FindActiveScene();
        switch (FindWorldKind(scene)) {
            case PhysicsWorldKind::None:
                break;
            case PhysicsWorldKind::TwoD:
                if (const PhysicsWorld2D* const physics = scene->FindSystem<PhysicsWorld2D>(); physics->IsBuilt()) {
                    ReportWorld2D(*physics, report);
                }
                break;
            case PhysicsWorldKind::ThreeD:
                if (const PhysicsWorld3D* const physics = scene->FindSystem<PhysicsWorld3D>(); physics->IsBuilt()) {
                    ReportWorld3D(*physics, report);
                }
                break;
        }
        return report;
    }

}  // namespace BECore
