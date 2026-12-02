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

        /// By text: the ids of a progress are never interned
        Optional<size_t> FindStepByText(const TutorialDefinition& tutorial, StringView stepId) {
            for (size_t index = 0; index < tutorial.steps.size(); ++index) {
                if (tutorial.steps[index].id.ToStringView() == stepId) {
                    return index;
                }
            }
            return {};
        }

        bool Contains(const Vector<String>& texts, StringView text) {
            for (const String& entry : texts) {
                if (entry == text) {
                    return true;
                }
            }
            return false;
        }

    }  // namespace

    TutorialRunner::TutorialRunner(const TutorialLibrary& library, ITutorialHost& host, TutorialProgress& progress) : _library(library), _host(host), _progress(progress) {}

    std::expected<void, TutorialError> TutorialRunner::Start(StringView tutorialId) {
        const auto found = FindStartable(tutorialId);
        if (!found.has_value()) {
            return std::unexpected(found.error());
        }
        if (const TutorialRecord* record = _progress.Find(tutorialId); record != nullptr && record->state != TutorialRecordState::InProgress) {
            return std::unexpected(TutorialError{TutorialStatus::finished, Format("Tutorial '{}' is finished, only a replay starts it again", tutorialId)});
        }
        Run(**found);
        return {};
    }

    std::expected<void, TutorialError> TutorialRunner::Replay(StringView tutorialId) {
        const auto found = FindStartable(tutorialId);
        if (!found.has_value()) {
            return std::unexpected(found.error());
        }
        _progress.Forget(tutorialId);
        Run(**found);
        return {};
    }

    std::expected<const TutorialDefinition*, TutorialError> TutorialRunner::FindStartable(StringView tutorialId) const {
        const TutorialDefinition* tutorial = _library.Find(tutorialId);
        if (tutorial == nullptr) {
            return std::unexpected(TutorialError{TutorialStatus::unknown_tutorial, Format("There is no tutorial '{}'", tutorialId)});
        }
        if (_tutorial != nullptr) {
            return std::unexpected(TutorialError{TutorialStatus::busy, Format("Tutorial '{}' is running", _tutorial->id.ToStringView())});
        }
        return tutorial;
    }

    void TutorialRunner::Run(const TutorialDefinition& tutorial) {
        const TutorialRecord* record = _progress.Find(tutorial.id.ToStringView());
        const Optional<size_t> resume = record != nullptr ? FindStepByText(tutorial, record->step) : Optional<size_t>{};
        _passOver.clear();
        for (size_t index = 0; index < tutorial.steps.size(); ++index) {
            const TutorialStep& step = tutorial.steps[index];
            _passOver.push_back(record != nullptr && index != resume && !step.repeat && Contains(record->seen, step.id.ToStringView()));
        }
        _tutorial = &tutorial;
        EnterStep(resume.value_or(0), _host.GetTutorialContext());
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
                Activate();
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
        Finish(TutorialRecordState::Skipped);
        return true;
    }

    void TutorialRunner::Stop() {
        if (_phase != TutorialPhase::Idle) {
            EndRun();
        }
    }

    size_t TutorialRunner::FindNextStep(size_t index, const Context* context) const {
        const TutorialStep& step = _tutorial->steps[index];
        PoolString target = step.next;
        for (const TutorialBranch& branch : step.branches) {
            if (Holds(branch.when, context)) {
                target = branch.to;
                break;
            }
        }
        if (target.Empty()) {
            return index + 1;
        }
        if (target == TutorialNames::end) {
            return _tutorial->steps.size();
        }
        const Optional<size_t> found = _tutorial->FindStep(target);
        ASSERT(found.has_value(), "TutorialRunner: a target names no step, so the library did not pass the loader's checks");
        return found.value_or(_tutorial->steps.size());
    }

    void TutorialRunner::EndStep(const Context* context) {
        EnterStep(FindNextStep(_step, context), context);
    }

    void TutorialRunner::EnterStep(size_t index, const Context* context) {
        // Each pass takes a flag away, so a chain of them ends, and a step the run comes back to is shown
        while (index < _tutorial->steps.size() && _passOver[index]) {
            _passOver[index] = false;
            index = FindNextStep(index, context);
        }
        if (index >= _tutorial->steps.size()) {
            Finish(TutorialRecordState::Completed);
            return;
        }
        _step = index;
        _progress.SetStep({}, _tutorial->id.ToStringView(), _tutorial->steps[index].id.ToStringView());
        SetPhase(TutorialPhase::Waiting);
    }

    void TutorialRunner::Activate() {
        _progress.MarkSeen({}, _tutorial->id.ToStringView(), _tutorial->steps[_step].id.ToStringView());
        SetPhase(TutorialPhase::Active);
    }

    void TutorialRunner::Finish(TutorialRecordState state) {
        _progress.Finish({}, _tutorial->id.ToStringView(), state);
        EndRun();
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
