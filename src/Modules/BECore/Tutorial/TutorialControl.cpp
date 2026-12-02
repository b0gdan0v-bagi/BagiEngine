#include "TutorialControl.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/ClassMeta.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Tutorial/TutorialControlAnswers.h>
#include <BECore/Tutorial/TutorialHub.h>
#include <BECore/Tutorial/TutorialRunner.h>
#include <BECore/Tutorial/TutorialTarget.h>
#include <Generated/TutorialControlAnswers.gen.hpp>

namespace BECore {

    namespace {

        constexpr StringView kNoTutorial = "no_tutorial";
        constexpr StringView kNotRunning = "not_running";

        StringView CodeOf(TutorialStatus status) {
            // No default: a new status is a -Wswitch warning here, not a refusal under another's code
            switch (status) {
                case TutorialStatus::unknown_tutorial:
                    return "unknown_tutorial";
                case TutorialStatus::busy:
                    return "tutorial_busy";
                case TutorialStatus::finished:
                    return "tutorial_finished";
                case TutorialStatus::missing_situation:
                    return "missing_situation";
                case TutorialStatus::situation_failed:
                    return "situation_failed";
            }
            return ControlErrors::kInternalError;
        }

        StringView PhaseName(TutorialPhase phase) {
            switch (phase) {
                case TutorialPhase::Idle:
                    return "idle";
                case TutorialPhase::Waiting:
                    return "waiting";
                case TutorialPhase::Active:
                    return "active";
            }
            return "idle";
        }

        StringView RecordName(const TutorialRecord* record) {
            if (record == nullptr) {
                return "new";
            }
            switch (record->state) {
                case TutorialRecordState::InProgress:
                    return "inProgress";
                case TutorialRecordState::Completed:
                    return "completed";
                case TutorialRecordState::Skipped:
                    return "skipped";
            }
            return "new";
        }

        StringView InputName(TutorialInput input) {
            switch (input) {
                case TutorialInput::All:
                    return "all";
                case TutorialInput::Target:
                    return "target";
            }
            return "all";
        }

        /// Where @p target is on the screen of the active scene; empty with no scene to look in
        Optional<Rect> FindShownTarget(const TutorialRunner& runner, const TutorialTarget& target) {
            const SceneManager* scenes = CoreManager::FindSceneManager();
            Scene* scene = scenes != nullptr ? scenes->GetActiveScene() : nullptr;
            if (scene == nullptr) {
                return {};
            }
            String scratch;
            return FindTutorialTargetRect(*scene, target, runner.GetHost(), scratch);
        }

        /// The runner is asked of the hub here, not passed in: what a method did may have detached it
        void ReplyState(ControlCall& call, const TutorialHub& hub) {
            TutorialStateAnswer answer;
            const TutorialRunner* runner = hub.GetRunner();
            answer.attached = runner != nullptr;
            answer.phase = TextView(PhaseName(runner != nullptr ? runner->GetPhase() : TutorialPhase::Idle));
            if (runner != nullptr) {
                if (const TutorialStep* step = runner->GetStep()) {
                    answer.confirm = step->confirm;
                    answer.step = step->id;
                    answer.stepCount = runner->GetTutorial()->steps.size();
                    answer.stepIndex = runner->GetStepIndex();
                    answer.tutorial = runner->GetTutorial()->id;
                }
                if (runner->GetPhase() == TutorialPhase::Active) {
                    const TutorialStep& step = *runner->GetStep();
                    answer.input = TextView(InputName(step.input));
                    answer.target = FindShownTarget(*runner, step.target);
                }
                if (!runner->GetText().empty()) {
                    answer.text = TextView(runner->GetText());
                }
                const Vector<TutorialDefinition>& tutorials = runner->GetLibrary().tutorials;
                answer.tutorials.reserve(tutorials.size());
                for (const TutorialDefinition& tutorial : tutorials) {
                    TutorialEntryAnswer entry;
                    entry.id = tutorial.id;
                    entry.state = TextView(RecordName(runner->GetProgress().Find(tutorial.id.ToStringView())));
                    answer.tutorials.push_back(entry);
                }
            }
            call.ReplyObject(answer);
        }

        /// The attached runner, or null after the call was answered with `no_tutorial`
        TutorialRunner* RequireRunner(ControlCall& call, const TutorialHub& hub) {
            TutorialRunner* runner = hub.GetRunner();
            if (runner == nullptr) {
                call.Fail(kNoTutorial, "no game has a tutorial attached");
            }
            return runner;
        }

        void HandleStart(ControlCall& call, const TutorialHub& hub) {
            const JsonView params = call.Params();
            const auto id = RequireParamString(params, "id");
            if (!id.has_value()) {
                call.Fail(id.error());
                return;
            }
            const auto replay = GetParamBool(params, "replay");
            if (FindParam(params, "replay").has_value() && !replay.has_value()) {
                call.Fail(ControlErrors::kInvalidParams, "'replay' has to be a boolean");
                return;
            }
            TutorialRunner* runner = RequireRunner(call, hub);
            if (runner == nullptr) {
                return;
            }
            const auto started = replay.value_or(false) ? runner->Replay(*id) : runner->Start(*id);
            if (!started.has_value()) {
                const TutorialStatus status = started.error().status;
                // The runner's message of an unknown id repeats it whole, and the id is the client's
                call.Fail(CodeOf(status), status == TutorialStatus::unknown_tutorial ? Format("there is no tutorial '{}'", ShownClientText(*id)) : started.error().message);
                return;
            }
            ReplyState(call, hub);
        }

        /// A method that moves the running tutorial: @p move is false when none runs
        void HandleMove(ControlCall& call, const TutorialHub& hub, bool (TutorialRunner::*move)()) {
            TutorialRunner* runner = RequireRunner(call, hub);
            if (runner == nullptr) {
                return;
            }
            if (!(runner->*move)()) {
                call.Fail(kNotRunning, "no tutorial is running");
                return;
            }
            ReplyState(call, hub);
        }

    }  // namespace

    void RegisterTutorialControl(ControlService& service, TutorialHub& hub) {
        service.RegisterHandler("tutorial_state", [&hub](ControlCall& call) { ReplyState(call, hub); });
        service.RegisterHandler("tutorial_start", [&hub](ControlCall& call) { HandleStart(call, hub); });
        service.RegisterHandler("tutorial_advance", [&hub](ControlCall& call) { HandleMove(call, hub, &TutorialRunner::Advance); });
        service.RegisterHandler("tutorial_skip", [&hub](ControlCall& call) { HandleMove(call, hub, &TutorialRunner::Skip); });

        service.DescribeMethod("tutorial_state", {"The tutorial that runs, its step, text and target, and the state of every tutorial", {}, /*quiet=*/true});
        service.DescribeMethod("tutorial_start", {"Starts a tutorial, or goes on with an unfinished one",
                                                  {{"id", "string", true, "the id of the tutorial"}, {"replay", "boolean", false, "true forgets what was done and starts anew"}}});
        service.DescribeMethod("tutorial_advance", {"Ends the current step as if it were done, without doing what it asks of the player", {}});
        service.DescribeMethod("tutorial_skip", {"Leaves the running tutorial as skipped", {}});
    }

}  // namespace BECore
