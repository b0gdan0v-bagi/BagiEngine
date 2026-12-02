#include "TutorialRunner.h"

#include <BECore/Tutorial/TutorialHost.h>
#include <BECore/Values/Context.h>
#include <bit>

namespace BECore {

    namespace {

        /// A condition holds only when it can be read: evaluating a value over a level with no object is a bug of the caller (`Value::Get`)
        bool Holds(const Value<bool>& condition, const Context* context) {
            if (condition.IsConst()) {
                return condition.GetConst();
            }
            if (context == nullptr) {
                return false;
            }
            for (unsigned levels = condition.Reads(); levels != 0; levels &= levels - 1) {
                if (context->Object(static_cast<LevelIndex>(std::countr_zero(levels))) == nullptr) {
                    return false;
                }
            }
            return condition.Evaluate(*context);
        }

    }  // namespace

    TutorialRunner::TutorialRunner(const TutorialLibrary& library, ITutorialHost& host) : _library(library), _host(host) {}

    std::expected<void, TutorialError> TutorialRunner::Start(StringView tutorialId) {
        const TutorialDefinition* tutorial = _library.Find(tutorialId);
        if (tutorial == nullptr) {
            return std::unexpected(TutorialError{TutorialStatus::unknown_tutorial, Format("There is no tutorial '{}'", tutorialId)});
        }
        if (_tutorial != nullptr) {
            return std::unexpected(TutorialError{TutorialStatus::busy, Format("Tutorial '{}' is running", _tutorial->id.ToStringView())});
        }
        _tutorial = tutorial;
        EnterStep(0);
        return {};
    }

    void TutorialRunner::Update() {
        if (_phase == TutorialPhase::Idle) {
            return;
        }
        const Context* context = _host.GetTutorialContext();
        const TutorialStep& step = _tutorial->steps[_step];
        // No event is listened to yet, so a step that names one waits for it
        if (_phase == TutorialPhase::Waiting) {
            if (step.startEvent.Empty() && Holds(step.when, context)) {
                SetPhase(TutorialPhase::Active);
            }
        } else if (step.doneEvent.Empty() && step.done.has_value() && Holds(*step.done, context)) {
            EndStep(context);
        }
    }

    bool TutorialRunner::Confirm() {
        if (_phase != TutorialPhase::Active || !_tutorial->steps[_step].confirm) {
            return false;
        }
        EndStep(_host.GetTutorialContext());
        return true;
    }

    bool TutorialRunner::Advance() {
        if (_phase == TutorialPhase::Idle) {
            return false;
        }
        EndStep(_host.GetTutorialContext());
        return true;
    }

    bool TutorialRunner::Skip() {
        if (_phase == TutorialPhase::Idle) {
            return false;
        }
        EndRun();
        return true;
    }

    void TutorialRunner::Stop() {
        if (_phase != TutorialPhase::Idle) {
            EndRun();
        }
    }

    size_t TutorialRunner::FindNextStep(const Context* context) const {
        const TutorialStep& step = _tutorial->steps[_step];
        PoolString target = step.next;
        for (const TutorialBranch& branch : step.branches) {
            if (Holds(branch.when, context)) {
                target = branch.to;
                break;
            }
        }
        if (target.Empty()) {
            return _step + 1;
        }
        if (target == TutorialNames::end) {
            return _tutorial->steps.size();
        }
        const Optional<size_t> found = _tutorial->FindStep(target);
        ASSERT(found.has_value(), "TutorialRunner: a target names no step, so the library did not pass the loader's checks");
        return found.value_or(_tutorial->steps.size());
    }

    void TutorialRunner::EndStep(const Context* context) {
        EnterStep(FindNextStep(context));
    }

    void TutorialRunner::EnterStep(size_t index) {
        if (index >= _tutorial->steps.size()) {
            EndRun();
            return;
        }
        _step = index;
        SetPhase(TutorialPhase::Waiting);
    }

    void TutorialRunner::EndRun() {
        _tutorial = nullptr;
        _step = 0;
        SetPhase(TutorialPhase::Idle);
    }

    void TutorialRunner::SetPhase(TutorialPhase phase) {
        _phase = phase;
        ++_version;
    }

}  // namespace BECore
