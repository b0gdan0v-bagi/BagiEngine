#include "PhysicsSimulationControl.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <Physics/PhysicsSimulation.h>

namespace BECore {

    namespace {

        ControlError ToControlError(PhysicsStepRefusal refusal) {
            switch (refusal) {
                case PhysicsStepRefusal::NotPlaying:
                    return MakeControlError("not_playing", "the scenes are edited: a step needs the game to be played");
                case PhysicsStepRefusal::NotPaused:
                    return MakeControlError("not_paused", "the physics runs: pause it with `physics_pause` first");
                case PhysicsStepRefusal::NoWorld:
                    break;
            }
            return MakeControlError("no_world", "the active scene has no physics world that could be stepped");
        }

        void HandlePause(ControlCall& call) {
            PhysicsSimulation& simulation = PhysicsSimulation::GetInstance();
            if (FindParam(call.Params(), "paused")) {
                const Optional<bool> paused = GetParamBool(call.Params(), "paused");
                if (!paused) {
                    call.Fail(ControlErrors::kInvalidParams, "'paused' has to be a boolean");
                    return;
                }
                simulation.SetPaused(*paused);
            }
            call.ReplyObject(simulation.MakeReport());
        }

        void HandleStep(ControlCall& call) {
            PhysicsSimulation& simulation = PhysicsSimulation::GetInstance();
            if (const auto stepped = simulation.StepOnce(); !stepped) {
                call.Fail(ToControlError(stepped.error()));
                return;
            }
            call.ReplyObject(simulation.MakeReport());
        }

    }  // namespace

    void RegisterPhysicsSimulationControl(ControlService& service) {
        service.RegisterHandler("physics_pause", HandlePause);
        service.RegisterHandler("physics_step", HandleStep);

        service.DescribeMethod("physics_pause",
                               {"Reads the physics of the active scene, or pauses and resumes it apart from the game", {{"paused", "boolean", false, "true stops the simulation of the physics"}}});
        service.DescribeMethod("physics_step", {"Steps the paused physics once while the game is played. Fails with not_playing, not_paused or no_world", {}});
    }

}  // namespace BECore
