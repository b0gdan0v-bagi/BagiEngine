#include "PhysicsPanelModel.h"

#include <BECore/Edit/PlayEvents.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Time/FrameDemand.h>
#include <Events/RenderEvents.h>
#include <Generated/PhysicsPanelModel.gen.hpp>
#include <Physics/PhysicsSimulation.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/RemoteEditor/RemoteSessionRegistry.h>

namespace BECore {

    namespace {

        /// How often the step time of a running world is shown anew: at every frame it cannot be read
        constexpr std::chrono::milliseconds kStepTimeRefresh{250};

        bool IsLocal() {
            return RemoteSessionRegistry::GetInstance().GetRemote() == nullptr;
        }

        void ShowCount(String& out, int32_t& shown, int32_t value, StringView label) {
            if (shown != value) {
                shown = value;
                out.clear();
                AppendFormat(out, "{}: {}", label, value);
            }
        }

    }  // namespace

    PhysicsPanelModel::~PhysicsPanelModel() {
        PhysicsSimulation::GetInstance().SetPaused(false);
    }

    TypedRef PhysicsPanelModel::GetObject() {
        return TypedRef::Of(_view);
    }

    void PhysicsPanelModel::Initialize() {
        Subscribe<RenderEvents::NewFrameEvent, &PhysicsPanelModel::OnNewFrame>(this);
        Subscribe<ScenesWillRestoreEvent, &PhysicsPanelModel::OnScenesWillRestore>(this);
    }

    void PhysicsPanelModel::Update() {
        const bool local = IsLocal();
        const PhysicsSimulation& simulation = PhysicsSimulation::GetInstance();
        const PhysicsSimulationReport report = local ? simulation.MakeReport() : PhysicsSimulationReport{};
        _view.local = local;
        _view.paused = report.paused;
        _view.canStep = local && simulation.CheckStep().has_value();
        _view.hasWorld = report.built;
        _view.noWorld = local && !report.built;
        if (report.built) {
            ShowNumbers(report);
        } else {
            _stepMs = -1.0f;  // the next world's step time is shown at once
        }
    }

    void PhysicsPanelModel::ShowNumbers(const PhysicsSimulationReport& report) {
        ShowCount(_view.bodies, _bodies, report.bodies, "Bodies");
        ShowCount(_view.awakeBodies, _awakeBodies, report.awakeBodies, "Awake bodies");
        ShowCount(_view.contacts, _contacts, report.contacts, "Contacts");
        if (report.stepMs == _stepMs) {
            return;
        }
        const Clock::time_point now = Clock::now();
        if (report.paused || _stepMs < 0.0f || now - _stepTimeShownAt >= kStepTimeRefresh) {
            _stepMs = report.stepMs;
            _stepTimeShownAt = now;
            _view.stepTime.clear();
            AppendFormat(_view.stepTime, "Step time: {:.2f} ms", report.stepMs);
        }
    }

    bool PhysicsPanelModel::RunCommand(StringView id, StringView /*argument*/) {
        const bool pause = id == EditorCommandIds::kPhysicsPause.View();
        if (!pause && id != EditorCommandIds::kPhysicsStep.View()) {
            return false;
        }
        if (!IsLocal()) {
            return true;
        }
        PhysicsSimulation& simulation = PhysicsSimulation::GetInstance();
        if (pause) {
            simulation.SetPaused(!simulation.IsPaused());
        } else if (simulation.CheckStep()) {
            _stepRequested = true;
            CoreManager::GetFrameDemand().Request();
        }
        Update();
        return true;
    }

    void PhysicsPanelModel::OnNewFrame() {
        if (!_stepRequested) {
            return;
        }
        _stepRequested = false;
        // StepOnce() asks again. A refusal is not reported: the panel shows the state that refused
        if (IsLocal()) {
            static_cast<void>(PhysicsSimulation::GetInstance().StepOnce());
        }
    }

    void PhysicsPanelModel::OnScenesWillRestore() {
        _stepRequested = false;
    }

}  // namespace BECore
