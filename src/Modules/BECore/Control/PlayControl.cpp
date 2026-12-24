#include "PlayControl.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/PlayControlAnswers.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Save/ScriptStore.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <BECore/Time/Time.h>

namespace BECore {

    namespace {

        constexpr StringView kNotEditor = "not_editor";

        /// What the handlers of one registration share
        struct PlaySource : RefCounted {
            PlaySource(PlaySession& played, RunModeProvider provider) : session(played), runMode(std::move(provider)) {}

            PlaySession& session;
            RunModeProvider runMode;
        };

        void HandlePlayState(ControlCall& call, PlaySource& source, PlayState wanted) {
            if (source.runMode() != RunMode::Editor) {
                call.Fail(kNotEditor, "the app can be played and stopped only in the Editor run mode");
                return;
            }
            if (wanted == PlayState::Play) {
                source.session.Play(true, ScriptStoreSide::Test);
            } else {
                source.session.Stop();
            }
            ControlPlayStateAnswer answer;
            answer.playState = EnumUtils<PlayState>::ToPoolString(source.session.GetState());
            if (wanted == PlayState::Play) {
                answer.note = FindUndrawn3DNote();
                answer.testValues = CoreManager::GetScriptStore().GetSide() == ScriptStoreSide::Test;
            }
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

    void RegisterPlayControl(ControlService& service, PlaySession& session, Time& time, RunModeProvider runMode) {
        const IntrusivePtr<PlaySource> source = New<PlaySource>(session, std::move(runMode));
        service.RegisterHandler("play", [source](ControlCall& call) { HandlePlayState(call, *source, PlayState::Play); });
        service.RegisterHandler("stop", [source](ControlCall& call) { HandlePlayState(call, *source, PlayState::Edit); });
        service.RegisterHandler("set_time_scale", [&service, &time](ControlCall& call) { HandleSetTimeScale(call, service, time); });

        service.DescribeMethod("play", {"Starts the app from the edited scenes; the scene cannot be saved until stop. Fails with not_editor in the Play mode", {}});
        service.DescribeMethod("stop", {"Stops the app and brings the scenes back as they were at play. Fails with not_editor in the Play mode", {}});
        service.DescribeMethod("set_time_scale", {"How fast game time goes by on the real clock; stop sets it back to 1. Fails with manual_clock on the manual clock",
                                                  {{"scale", "number", true, Format("{} to {}", Time::kMinTimeScale, Time::kMaxTimeScale)}}});
    }

}  // namespace BECore
