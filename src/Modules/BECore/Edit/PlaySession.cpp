#include "PlaySession.h"

#include <BECore/Animation/TweenManager.h>
#include <BECore/Audio/AudioManager.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/DrawWriteLedger.h>
#include <BECore/Edit/PlayEvents.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/CursorCapture.h>
#include <BECore/Input/InputMap.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Time/PlayPause.h>
#include <BECore/Time/Time.h>
#include <BECore/UI/UIChartData.h>
#include <BECore/UI/UIDocumentHotReload.h>
#include <BECore/UI/UIVars.h>
#include <BECore/UI/UIWindows.h>

namespace BECore {

    namespace {

        /// Ahead of a restore, while every object is alive
        void LetGoOfSceneObjects() {
            ScenesWillRestoreEvent::Emit();
            CoreManager::GetDrawWriteLedger().ReleaseObjects();
        }

        /// What a game left running would write into the restored scenes or go on sounding
        void EndWhatTheGameLeft() {
            CoreManager::GetTweens().Clear();
            CoreManager::GetAudio().StopAll();
            CoreManager::GetUIVars().Clear();
            CoreManager::GetUIChartData().Clear();
            CoreManager::GetUIWindows().Clear();
            CoreManager::GetInputMap().ReleaseAll();  // what is held was pressed in the game that ended
            CoreManager::GetCursorCapture().Request(false);
            CoreManager::GetTime().SetTimeScale(Time::kNormalTimeScale);
            if (!CoreManager::GetControlService().IsManualClock()) {
                CoreManager::GetPause().SetPaused(false);
            }
        }

    }  // namespace

    void PlaySession::BeginEditing() {
        ASSERT(!_snapshot, "A running Play ends with Stop()");
        _state = PlayState::Edit;
    }

    void PlaySession::Play(bool fromEditor, ScriptStoreSide saves) {
        if (_state != PlayState::Edit || _stopping) {
            return;
        }
        // Ahead of the ledger's look and of the capture, which both take what the scenes hold now
        ScenesWillCaptureEvent::Emit();
        const SceneManager* const scenes = CoreManager::FindSceneManager();
        if (scenes != nullptr) {
            // The last look while the scenes are edited: the records then name the elements as the snapshot holds them
            for (const IntrusivePtr<Scene>& scene : scenes->GetScenes()) {
                if (scene) {
                    CoreManager::GetDrawWriteLedger().Observe(*scene);
                }
            }
        }
        _snapshot = scenes != nullptr ? SceneStateSnapshot::Capture(*scenes) : SceneStateSnapshot{};
        CoreManager::GetSceneEditHistory().OpenTrial();
        ScriptStore& store = CoreManager::GetScriptStore();
        store.UseSide(saves);
        if (store.GetSide() == ScriptStoreSide::Test) {
            _levelsAtTestPlay = CoreManager::GetAudio().GetSettings();
        }
        _qualityAtPlay = CoreManager::GetRenderQuality().GetLevel();
        _shownByEditor = fromEditor;
        _state = PlayState::Play;
        ScenesCapturedEvent::Emit();
        if (_host != nullptr) {
            _host->StartPlay();
        }
    }

    void PlaySession::Stop() {
        if (!_snapshot || _stopping) {
            return;
        }
        _stopping = true;
        LetGoOfSceneObjects();
        _state = PlayState::Edit;
        // Ahead of the host, so that an app that saves its levels as it stops saves the ones from before the test
        if (const Optional<AudioSettings> levels = eastl::exchange(_levelsAtTestPlay, {})) {
            CoreManager::GetAudio().ApplySettings(*levels);
        }
        // On either side of the store: the editor has no switch, so a level the game chose would stay in its viewport unseen
        if (const Optional<QualityLevel> quality = eastl::exchange(_qualityAtPlay, {})) {
            CoreManager::GetRenderQuality().SetLevel(*quality);
        }
        if (_host != nullptr) {
            _host->StopPlay();
        }
        EndWhatTheGameLeft();  // after the host, whose game may still start some of it
        SceneManager* const scenes = CoreManager::FindSceneManager();
        const bool restored = scenes == nullptr || _snapshot->Restore(*scenes);
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        history.DropTrial();
        CoreManager::GetUIDocumentHotReload().DropStepsAfterPlay();
        if (!restored) {
            history.MarkChangedOutside();
        }
        _snapshot.reset();
        if (_host != nullptr) {
            _host->ScenesRestored();
        }
        CoreManager::GetScriptStore().UseSide(ScriptStoreSide::Person);  // last: what the game writes as it ends stays with its own values
        _stopping = false;
        ScenesRestoredEvent::Emit();
    }

    void PlaySession::RestartRun(const SceneStateSnapshot& runStart) {
        RestartRunWith([&runStart](SceneManager& scenes) { return runStart.Restore(scenes); });
    }

    bool PlaySession::RestartRunWith(FunctionRef<bool(SceneManager& scenes)> restore) {
        SceneManager* const scenes = CoreManager::FindSceneManager();
        if (_state != PlayState::Play || _stopping || scenes == nullptr) {
            return false;
        }
        _restarting = true;
        LetGoOfSceneObjects();
        EndWhatTheGameLeft();
        const bool restored = restore(*scenes);
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        if (_snapshot) {
            // A trial of its own for the run that starts now
            history.DropTrial();
            history.OpenTrial();
        } else {
            history.DropSteps();
        }
        if (!restored) {
            history.MarkChangedOutside();
        }
        _restarting = false;
        ScenesRestoredEvent::Emit();
        return true;
    }

    void PlaySession::ApplyRequests(RunMode mode) {
        const bool inEditor = mode == RunMode::Editor;
        if (const Optional<PlayState> requested = eastl::exchange(_requested, {})) {
            if (*requested == PlayState::Play) {
                Play(inEditor, _requestedSaves);
            } else {
                Stop();
            }
        }
        if (!inEditor) {
            Play(false);  // the Play mode has nothing to edit with: it runs the scenes as they are
        } else if (_state == PlayState::Play) {
            _shownByEditor = true;
        }
    }

    bool PlaySession::DropsGameInput() const {
        return IsEditing() || CoreManager::GetPause().IsPaused();
    }

    void PlaySession::Reset() {
        CoreManager::GetSceneEditHistory().DropTrial();
        CoreManager::GetDrawWriteLedger().Clear();
        CoreManager::GetScriptStore().UseSide(ScriptStoreSide::Person);
        CoreManager::GetCursorCapture().Reset();
        _host = nullptr;
        _snapshot.reset();
        _requested.reset();
        _levelsAtTestPlay.reset();
        _qualityAtPlay.reset();
        _state = PlayState::Play;
        _shownByEditor = false;
        _stopping = false;
        _restarting = false;
    }

}  // namespace BECore
