#include "StressRunComponent.h"

#include <BECore/Control/ControlService.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Profiler/FrameStats/FrameStatsCollector.h>
#include <BECore/Renderer/IRenderer.h>
#include <Events/ApplicationEvents.h>
#include <Events/SceneEvents.h>
#include <Generated/StressRunComponent.gen.hpp>
#include <SDL3/SDL_platform.h>
#include <Stress/StressGame.h>
#include <Stress/StressPage.h>

namespace BECore::Stress {

    void StressRunComponent::OnAttached() {
        SubscribeInScene<SceneEvents::SceneUpdateEvent, &StressRunComponent::OnUpdate>(this);
    }

    void StressRunComponent::OnUpdate(const SceneEvents::SceneUpdateEvent&) {
        StressGame* game = StressGame::GetActive();
        if (game == nullptr) {
            return;
        }
        game->SyncStateVersion();
        ApplyBatchingChoice(game->GetSettings());
        FrameStatsCollector& frameStats = CoreManager::GetFrameStats();
        frameStats.SetCounter(_counterName, game->GetState().GetCount());

        const StressSettings& settings = game->GetSettings();
        if (_done || !settings.IsMeasuring() || RefuseWithout3D(*game)) {
            return;
        }
        if (settings.ramp) {
            UpdateRamp(*game);
        } else {
            UpdateFixed(*game);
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

    bool StressRunComponent::RefuseWithout3D(const StressGame& game) {
        const IntrusivePtr<IRenderer>& renderer = CoreManager::GetRenderer();
        if (game.GetState().GetScene() != StressScene::Cubes || !renderer) {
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

    const FrameStats* StressRunComponent::TakeNewFrame() {
        const FrameStats* last = CoreManager::GetFrameStats().GetLast();
        if (last == nullptr || last->frame == _lastTaken) {
            return nullptr;
        }
        _lastTaken = last->frame;
        return last->paused ? nullptr : last;
    }

    void StressRunComponent::UpdateFixed(const StressGame& game) {
        const StressSettings& settings = game.GetSettings();
        const StressState& state = game.GetState();
        if (state.Version() != _seenVersion) {
            // The frame that notices a change is the one that builds what it changed (this update runs inside the frame after the last finished
            // one); the warm-up runs after it. The samples taken so far were of another scene or count: they go, and the buffer is made once
            // (a Reserve that has the room allocates nothing)
            _seenVersion = state.Version();
            _firstMeasured = CoreManager::GetFrameStats().GetFrameCount() + 1 + settings.warmup + 1;
            _recorder.Reserve(settings.frames);
        }

        const FrameStats* frame = TakeNewFrame();
        if (frame != nullptr && frame->frame >= _firstMeasured) {
            _recorder.Add(SampleOf(*frame));
        }
        if (_recorder.Size() >= settings.frames) {
            FinishFixed(game);
        }
    }

    void StressRunComponent::UpdateRamp(StressGame& game) {
        const StressSettings& settings = game.GetSettings();
        if (!_ramp) {
            if (settings.measure == StressMeasure::Frame && IsManualClock()) {
                LOG_WARNING("StressRunComponent: the measure frame on a manual clock holds the idle between steps");
            }
            _ramp.emplace(settings.measure, settings.budgetMs);  // the state already shows kRampStart (StressGame)
        }
        const FrameStats* frame = TakeNewFrame();
        if (frame == nullptr) {
            return;
        }
        const RampNext next = _ramp->OnFrame(SampleOf(*frame));
        if (next.done) {
            FinishRamp(game);
        } else {
            game.GetState().SetCount(next.count);  // the scene builds it in this frame or the next; the settle frames cover that
        }
    }

    bool StressRunComponent::IsManualClock() {
        return CoreManager::GetControlService().IsManualClock();
    }

    RunTarget StressRunComponent::TargetOf(const StressGame& game) {
        RunTarget target;
        if (const IntrusivePtr<IRenderer>& renderer = CoreManager::GetRenderer()) {
            target.backend = BackendNameOf(renderer->GetTypeMeta().typeName, renderer->GetGeometryDetail());
        }
        target.platform = SDL_GetPlatform();
        target.shadow = game.GetState().GetScene() == StressScene::Cubes && !game.GetSettings().noShadow;
        return target;
    }

    void StressRunComponent::FinishFixed(const StressGame& game) {
        _done = true;
        const StressSettings& settings = game.GetSettings();
        StressRunContext context;
        context.scene = game.GetState().GetScene();
        context.count = game.GetState().GetCount();
        context.warmup = settings.warmup;
        context.interleave = settings.interleave;
        context.atlases = settings.atlases;
        const IntrusivePtr<IRenderer>& renderer = CoreManager::GetRenderer();
        context.batching = renderer && renderer->IsBatchingEnabled();
        context.manualClock = IsManualClock();
        context.allocTracking = AllocTracker::kEnabled;
        context.load = settings.load;
        context.target = TargetOf(game);
        const String line = FormatJsonLine(_recorder.Summarize(), context);
        Print(line);
        EndRun(line);
    }

    void StressRunComponent::FinishRamp(const StressGame& game) {
        _done = true;
        const StressSettings& settings = game.GetSettings();
        RampRunContext context;
        context.scene = game.GetState().GetScene();
        context.interleave = settings.interleave;
        context.atlases = settings.atlases;
        context.manualClock = IsManualClock();
        context.allocTracking = AllocTracker::kEnabled;
        context.budgetMs = settings.budgetMs;
        context.load = settings.load;
        context.target = TargetOf(game);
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
