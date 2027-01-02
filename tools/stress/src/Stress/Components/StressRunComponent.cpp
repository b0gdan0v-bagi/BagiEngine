#include "StressRunComponent.h"

#include <BECore/Control/ControlService.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Profiler/FrameStats/FrameStatsCollector.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Scene/Scene.h>
#include <Events/ApplicationEvents.h>
#include <Events/SceneEvents.h>
#include <Generated/StressRunComponent.gen.hpp>
#include <Physics/PhysicsSimulation.h>
#include <Physics/PhysicsWorld2D.h>
#include <Physics/PhysicsWorld3D.h>
#include <SDL3/SDL_platform.h>
#include <Stress/StressContext.h>
#include <Stress/StressGame.h>
#include <Stress/StressPage.h>

namespace BECore::Stress {

    void StressRunComponent::OnAttached() {
        SubscribeInScene<SceneEvents::SceneUpdateEvent, &StressRunComponent::OnUpdate>(this);
    }

    void StressRunComponent::OnUpdate(const SceneEvents::SceneUpdateEvent&) {
        StressContext* const context = FindStressContext(GetScene());
        if (context == nullptr) {
            return;
        }
        // The reflected `stateVersion` is the game's: a scene of another game has none to feed
        if (StressGame* const game = StressGame::GetActive()) {
            game->SyncStateVersion();
        }
        ApplyBatchingChoice(context->GetSettings());
        FrameStatsCollector& frameStats = CoreManager::GetFrameStats();
        frameStats.SetCounter(_counterName, context->GetState().GetCount());

        const StressSettings& settings = context->GetSettings();
        if (_done || !settings.IsMeasuring() || RefuseWithout3D(*context)) {
            return;
        }
        if (settings.ramp) {
            UpdateRamp(*context);
        } else {
            UpdateFixed(*context);
        }
    }

    void StressRunComponent::ApplyBatchingChoice(const StressSettings& settings) {
        if (!settings.noBatching || _batchingOff) {
            return;
        }
        // The first update comes after the application has made the renderer and its backend has turned the batcher on
        if (const IntrusivePtr<IRenderer>& renderer = CoreManager::GetRenderer()) {
            renderer->SetBatchingEnabled(false);
            _batchingOff = true;
        }
    }

    bool StressRunComponent::RefuseWithout3D(const StressContext& stress) {
        const IntrusivePtr<IRenderer>& renderer = CoreManager::GetRenderer();
        if (!IsLoadIn3D(stress.GetState().GetScene()) || !renderer) {
            return false;
        }
        const std::expected<IGpuDevice*, String> device = RequireGpuDevice(*renderer);
        if (device) {
            return false;
        }
        _done = true;
        // tools/perf/stress_frames.py knows this refusal by its words
        const String reason = Format("no measurement without 3D: {}", device.error());
        LOG_ERROR("StressRunComponent: {}", reason);
        EndRun(reason);
        return true;
    }

    PhysicsNumbers StressRunComponent::ReadPhysics() {
        const PhysicsSimulationReport report = PhysicsSimulation::GetInstance().MakeReport();
        PhysicsNumbers physics;
        // Box2D keeps the time of its last step, which is of this frame only when the frame stepped
        physics.stepMs = report.steps != _seenSteps ? static_cast<double>(report.stepMs) : 0.0;
        physics.contacts = report.contacts;
        physics.awakeBodies = report.awakeBodies;
        _seenSteps = report.steps;
        return physics;
    }

    Optional<StressSample> StressRunComponent::TakeNewSample() {
        // The statistics seen now are of the frame of the update before, so the physics read then goes with them
        const PhysicsNumbers physics = eastl::exchange(_physics, ReadPhysics());
        const FrameStats* last = CoreManager::GetFrameStats().GetLast();
        if (last == nullptr || last->frame == _lastTaken) {
            return std::nullopt;
        }
        _lastTaken = last->frame;
        // A held frame is one the game did not advance in
        if (last->paused || last->frame < _firstMeasured) {
            return std::nullopt;
        }
        StressSample sample = SampleOf(*last);
        sample.physics = physics;
        return sample;
    }

    void StressRunComponent::UpdateFixed(const StressContext& stress) {
        const StressSettings& settings = stress.GetSettings();
        const StressState& state = stress.GetState();
        const bool changed = state.Version() != _seenVersion;
        if (changed) {
            // The samples taken so far were of another scene or count: they go, and the buffer is made once (a Reserve that has the room
            // allocates nothing)
            _seenVersion = state.Version();
            _recorder.Reserve(settings.frames);
        }
        if (changed || !stress.IsReadyToMeasure()) {
            // The frame that notices a change is the one that builds what it changed (this update runs inside the frame after the last finished
            // one); the warm-up runs after it, and after the last frame of a scene that is not ready yet
            _firstMeasured = CoreManager::GetFrameStats().GetOpenFrameNumber() + settings.warmup + 1;
        }

        if (const Optional<StressSample> sample = TakeNewSample()) {
            _recorder.Add(*sample);
        }
        if (_recorder.Size() >= settings.frames) {
            FinishFixed(stress);
        }
    }

    void StressRunComponent::UpdateRamp(StressContext& stress) {
        const StressSettings& settings = stress.GetSettings();
        if (!_ramp) {
            if (settings.measure == StressMeasure::Frame && IsManualClock()) {
                LOG_WARNING("StressRunComponent: the measure frame on a manual clock holds the idle between steps");
            }
            _ramp.emplace(settings.measure, settings.budgetMs);  // the state already shows kRampStart (StressGame)
        }
        if (!stress.IsReadyToMeasure()) {
            _firstMeasured = CoreManager::GetFrameStats().GetOpenFrameNumber() + 1;
        }
        const Optional<StressSample> sample = TakeNewSample();
        if (!sample) {
            return;
        }
        const RampNext next = _ramp->OnFrame(*sample);
        if (next.done) {
            FinishRamp(stress);
        } else {
            stress.GetState().SetCount(next.count);  // the scene builds it in this frame or the next; the settle frames cover that
        }
    }

    uint32_t StressRunComponent::GetPhysicsThreads() const {
        // Both systems are in every physics scene (the bodies register with each), so the scene on show says which world runs
        const StressContext* const stress = FindStressContext(GetScene());
        if (stress != nullptr && (stress->GetState().GetScene() == StressScene::Physics3D || stress->GetState().GetScene() == StressScene::Ride)) {
            const PhysicsWorld3D* const physics3D = GetScene().FindSystem<PhysicsWorld3D>();
            return physics3D != nullptr ? physics3D->GetThreadCount() : 0;
        }
        const PhysicsWorld2D* const physics = GetScene().FindSystem<PhysicsWorld2D>();
        return physics != nullptr ? physics->GetThreadCount() : 0;
    }

    bool StressRunComponent::IsManualClock() {
        return CoreManager::GetControlService().IsManualClock();
    }

    RunTarget StressRunComponent::TargetOf(const StressContext& stress) {
        RunTarget target;
        if (const IntrusivePtr<IRenderer>& renderer = CoreManager::GetRenderer()) {
            target.backend = BackendNameOf(renderer->GetTypeMeta().typeName, renderer->GetGeometryDetail());
            target.outputWidth = static_cast<uint32_t>(renderer->GetOutputWidth());
            target.outputHeight = static_cast<uint32_t>(renderer->GetOutputHeight());
        }
        target.platform = SDL_GetPlatform();
        const bool loadIn3D = IsLoadIn3D(stress.GetState().GetScene());
        target.shadow = loadIn3D && !stress.GetSettings().noShadow;
        target.culling = loadIn3D && !stress.GetSettings().noCulling;
        target.lod = stress.GetState().GetScene() == StressScene::Crowd && stress.GetSettings().lod;
        target.post = ToFlagValue(loadIn3D ? stress.GetSettings().post : StressPost{});
        target.ambientOcclusion = ToFlagValue(loadIn3D ? stress.GetSettings().ambientOcclusion : std::nullopt);
        return target;
    }

    void StressRunComponent::FinishFixed(const StressContext& stress) {
        _done = true;
        const StressSettings& settings = stress.GetSettings();
        StressRunContext context;
        context.scene = stress.GetState().GetScene();
        context.count = stress.GetState().GetCount();
        context.warmup = settings.warmup;
        context.interleave = settings.interleave;
        context.atlases = settings.atlases;
        const IntrusivePtr<IRenderer>& renderer = CoreManager::GetRenderer();
        context.batching = renderer && renderer->IsBatchingEnabled();
        context.manualClock = IsManualClock();
        context.allocTracking = AllocTracker::kEnabled;
        context.physicsThreads = GetPhysicsThreads();
        context.load = settings.load;
        context.target = TargetOf(stress);
        const String line = FormatJsonLine(_recorder.Summarize(), context);
        Print(line);
        EndRun(line);
    }

    void StressRunComponent::FinishRamp(const StressContext& stress) {
        _done = true;
        const StressSettings& settings = stress.GetSettings();
        RampRunContext context;
        context.scene = stress.GetState().GetScene();
        context.interleave = settings.interleave;
        context.atlases = settings.atlases;
        context.manualClock = IsManualClock();
        context.allocTracking = AllocTracker::kEnabled;
        context.budgetMs = settings.budgetMs;
        context.physicsThreads = GetPhysicsThreads();
        context.load = settings.load;
        context.target = TargetOf(stress);
        const String line = FormatRampLine(_ramp->GetResult(), settings.measure, context);
        Print(line);
        EndRun(line);
    }

    void StressRunComponent::EndRun(StringView result) {
        if (!ShowOnPage(result)) {
            ApplicationEvents::QuitEvent::Emit();
        }
    }

    void StressRunComponent::Print(const String& line) const {
        if (_sink) {
            _sink(line);
            return;
        }
        // Not a log line: the benchmark reads the last stdout line that starts with `{`
        std::fputs(line.c_str(), stdout);
        std::fputc('\n', stdout);
        std::fflush(stdout);
    }

}  // namespace BECore::Stress
