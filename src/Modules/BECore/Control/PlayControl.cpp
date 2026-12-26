#include "PlayControl.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/PlayControlAnswers.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Save/ScriptStore.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <BECore/Time/PlayPause.h>
#include <BECore/Time/Time.h>
#include <BECore/Widgets/EditorDocuments.h>

namespace BECore {

    namespace {

        /// What the handlers of one registration share
        struct PlaySource : RefCounted {
            PlaySource(PlaySession& played, RunModeProvider mode, UnsavedDocumentsProvider documents) : session(played), runMode(std::move(mode)), unsaved(std::move(documents)) {}

            PlaySession& session;
            RunModeProvider runMode;
            UnsavedDocumentsProvider unsaved;
        };

        /// Answers `not_editor` and returns true where there is nothing to play or stop
        bool RefuseOutsideEditor(ControlCall& call, PlaySource& source) {
            if (source.runMode() == RunMode::Editor) {
                return false;
            }
            call.Fail(EditorControlErrors::kNotEditor, "the app can be played and stopped only in the Editor run mode");
            return true;
        }

        void HandlePlay(ControlCall& call, const ControlService& service, PlaySource& source) {
            if (RefuseOutsideEditor(call, source)) {
                return;
            }
            PlayPause* const pause = service.GetPause();
            const Optional<bool> paused = GetParamBool(call.Params(), "paused");
            if (!paused && FindParam(call.Params(), "paused")) {
                call.Fail(ControlErrors::kInvalidParams, "'paused' has to be a boolean");
                return;
            }
            if (paused && pause == nullptr) {
                call.Fail(ControlErrors::kInternalError, "this service has no pause to drive");
                return;
            }
            // Ahead of the Play: a refused call starts nothing
            if (paused && !*paused && service.IsManualClock()) {
                call.Fail(ControlErrors::kManualClock, "the manual clock is a pause that only `step` advances; the app cannot be released");
                return;
            }
            source.session.Play(true, ScriptStoreSide::Test);
            if (paused) {
                pause->SetPaused(*paused);
            }
            ControlPlayStateAnswer answer;
            answer.playState = EnumUtils<PlayState>::ToPoolString(source.session.GetState());
            answer.note = FindUndrawn3DNote();
            answer.testValues = CoreManager::GetScriptStore().GetSide() == ScriptStoreSide::Test;
            answer.paused = pause != nullptr && pause->IsPaused();
            if (Vector<String> unsaved = source.unsaved ? source.unsaved() : Vector<String>{}; !unsaved.empty()) {
                answer.unsaved = std::move(unsaved);
            }
            call.ReplyObject(answer);
        }

        void HandleStop(ControlCall& call, PlaySource& source) {
            if (RefuseOutsideEditor(call, source)) {
                return;
            }
            source.session.Stop();
            ControlPlayStateAnswer answer;
            answer.playState = EnumUtils<PlayState>::ToPoolString(source.session.GetState());
            call.ReplyObject(answer);
        }

        void HandleSetTimeScale(ControlCall& call, const ControlService& service, Time& time) {
            const Optional<double> scale = GetParamNumber(call.Params(), "scale");
            if (!scale || !(*scale >= Time::kMinTimeScale && *scale <= Time::kMaxTimeScale)) {
                call.Fail(ControlErrors::kInvalidParams, Format("'scale' has to be a number from {} to {}", Time::kMinTimeScale, Time::kMaxTimeScale));
                return;
            }
            if (service.IsManualClock()) {
                call.Fail(ControlErrors::kManualClock, "the manual clock moves by the seconds of each `step`, which no scale changes");
                return;
            }
            time.SetTimeScale(*scale);
            ControlTimeScaleAnswer answer;
            answer.timeScale = time.GetTimeScale();
            call.ReplyObject(answer);
        }

    }  // namespace

    void RegisterPlayControl(ControlService& service, PlaySession& session, Time& time, RunModeProvider runMode, UnsavedDocumentsProvider unsaved) {
        const IntrusivePtr<PlaySource> source = New<PlaySource>(session, std::move(runMode), std::move(unsaved));
        service.RegisterHandler("play", [&service, source](ControlCall& call) { HandlePlay(call, service, *source); });
        service.RegisterHandler("stop", [source](ControlCall& call) { HandleStop(call, *source); });
        service.RegisterHandler("set_time_scale", [&service, &time](ControlCall& call) { HandleSetTimeScale(call, service, time); });

        service.DescribeMethod("play", {"Starts the app from the edited scenes; the scene cannot be saved until stop. Fails with not_editor in the Play mode",
                                        {{"paused", "boolean", false, "true holds the app, false releases it (manual_clock on the manual clock)"}},
                                        /*quiet=*/false,
                                        /*movesApp=*/true});
        service.DescribeMethod("stop", {"Stops the app and brings the scenes back as they were at play. Fails with not_editor in the Play mode", {}, /*quiet=*/false, /*movesApp=*/true});
        service.DescribeMethod("set_time_scale", {"How fast game time goes by on the real clock; stop sets it back to 1. Fails with manual_clock on the manual clock",
                                                  {{"scale", "number", true, Format("{} to {}", Time::kMinTimeScale, Time::kMaxTimeScale)}}});
    }

}  // namespace BECore
