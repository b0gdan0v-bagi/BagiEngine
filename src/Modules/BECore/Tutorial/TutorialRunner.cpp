#include "TutorialRunner.h"

#include <BECore/Tutorial/TutorialHost.h>
#include <BECore/Tutorial/TutorialHub.h>
#include <BECore/Tutorial/TutorialRead.h>
#include <BECore/Values/Context.h>

namespace BECore {

    namespace {

        /// A condition holds only when it can be read
        bool Holds(const Value<bool>& condition, const Context* context) {
            return ReadTutorialValue(condition, context).value_or(false);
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

    TutorialRunner::TutorialRunner(const TutorialLibrary& library, ITutorialHost& host, TutorialProgress& progress, UIStrings& strings)
        : _library(library), _host(host), _progress(progress), _text(library.context, strings) {}

    TutorialRunner::~TutorialRunner() {
        Detach();
    }

    void TutorialRunner::AttachTo(TutorialHub& hub) {
        Detach();
        hub.Hold({}, *this);
        _hub = &hub;
    }

    void TutorialRunner::Detach() {
        if (_hub != nullptr) {
            _hub->Release({});
            _hub = nullptr;
        }
    }

    std::expected<void, TutorialError> TutorialRunner::Start(StringView tutorialId) {
        const auto found = FindStartable(tutorialId);
        if (!found.has_value()) {
            return std::unexpected(found.error());
        }
        if (const TutorialRecord* record = _progress.Find(tutorialId); record != nullptr && record->state != TutorialRecordState::InProgress) {
            return std::unexpected(TutorialError{TutorialStatus::finished, Format("Tutorial '{}' is finished, only a replay starts it again", tutorialId)});
        }
        return Run(**found);
    }

    std::expected<void, TutorialError> TutorialRunner::Replay(StringView tutorialId) {
        const auto found = FindStartable(tutorialId);
        if (!found.has_value()) {
            return std::unexpected(found.error());
        }
        _progress.Forget(tutorialId);
        return Run(**found);
    }

    std::expected<const TutorialDefinition*, TutorialError> TutorialRunner::FindStartable(StringView tutorialId) const {
        const TutorialDefinition* tutorial = _library.Find(tutorialId);
        if (tutorial == nullptr) {
            return std::unexpected(TutorialError{TutorialStatus::unknown_tutorial, Format("There is no tutorial '{}'", tutorialId)});
        }
        if (_tutorial != nullptr) {
            return std::unexpected(TutorialError{TutorialStatus::busy, Format("Tutorial '{}' is running", _tutorial->id.ToStringView())});
        }
        for (const TutorialStep& step : tutorial->steps) {
            if (!step.situation.name.Empty() && !_host.HasTutorialSituation(step.situation.name)) {
                String message = Format("Tutorial '{}', step '{}': the game has no situation '{}'", tutorialId, step.id.ToStringView(), step.situation.name.ToStringView());
                return std::unexpected(TutorialError{TutorialStatus::missing_situation, std::move(message)});
            }
        }
        return tutorial;
    }

    std::expected<void, TutorialError> TutorialRunner::Run(const TutorialDefinition& tutorial) {
        const TutorialRecord* record = _progress.Find(tutorial.id.ToStringView());
        const Optional<size_t> resume = record != nullptr ? FindStepByText(tutorial, record->step) : Optional<size_t>{};
        _passOver.clear();
        for (size_t index = 0; index < tutorial.steps.size(); ++index) {
            const TutorialStep& step = tutorial.steps[index];
            _passOver.push_back(record != nullptr && index != resume && !step.repeat && Contains(record->seen, step.id.ToStringView()));
        }
        _tutorial = &tutorial;
        _deliveries.Listen(tutorial);
        return EnterStep(resume.value_or(0), _host.GetTutorialContext());
    }

    void TutorialRunner::Update() {
        if (_phase == TutorialPhase::Idle) {
            return;
        }
        const Context* context = _host.GetTutorialContext();
        if (_phase == TutorialPhase::Waiting) {
            LookForStart(context);
            return;
        }
        const uint64_t version = _version;
        LookForEnd(context);
        if (version == _version && _text.Refresh(*GetStep(), context)) {
            ++_version;
        }
    }

    bool TutorialRunner::Confirm() {
        if (_phase != TutorialPhase::Active || !_tutorial->steps[_step].confirm) {
            return false;
        }
        _deliveries.Drop();
        EndStep(_host.GetTutorialContext());
        return true;
    }

    bool TutorialRunner::Advance() {
        if (_phase == TutorialPhase::Idle) {
            return false;
        }
        _deliveries.Drop();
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

    void TutorialRunner::LookForStart(const Context* context) {
        const TutorialStep& step = _tutorial->steps[_step];
        const bool onEvent = !step.startEvent.Empty();
        if ((onEvent && !_deliveries.Has(step.startEvent)) || !Holds(step.when, context)) {
            // What came by now starts nothing, and what comes before the step is active does not end it
            _deliveries.Drop();
            return;
        }
        if (onEvent) {
            _deliveries.Take(step.startEvent);
        } else if (!_deliveries.FollowsTaken()) {
            _deliveries.Drop();
        }
        Activate(context);
    }

    void TutorialRunner::LookForEnd(const Context* context) {
        const TutorialStep& step = _tutorial->steps[_step];
        if (step.doneEvent.Empty()) {
            _deliveries.Drop();
            if (step.done.has_value() && Holds(*step.done, context)) {
                EndStep(context);
            }
        } else if (_deliveries.Has(step.doneEvent) && (!step.done.has_value() || Holds(*step.done, context))) {
            _deliveries.Take(step.doneEvent);
            EndStep(context);
        } else {
            _deliveries.Drop();
        }
    }

    void TutorialRunner::EndStep(const Context* context) {
        EnterStep(FindNextStep(_step, context), context);
    }

    std::expected<void, TutorialError> TutorialRunner::EnterStep(size_t index, const Context* context) {
        // Each pass takes a flag away, so a chain of them ends, and a step the run comes back to is shown
        while (index < _tutorial->steps.size() && _passOver[index]) {
            _passOver[index] = false;
            index = FindNextStep(index, context);
        }
        if (index >= _tutorial->steps.size()) {
            Finish(TutorialRecordState::Completed);
            return {};
        }
        _step = index;
        _progress.SetStep({}, _tutorial->id.ToStringView(), _tutorial->steps[index].id.ToStringView());
        SetPhase(TutorialPhase::Waiting);
        return PrepareSituation();
    }

    std::expected<void, TutorialError> TutorialRunner::PrepareSituation() {
        const TutorialDefinition& tutorial = *_tutorial;
        const TutorialStep& step = tutorial.steps[_step];
        if (step.situation.name.Empty()) {
            return {};
        }
        const uint64_t version = _version;
        // A refusal after the host left or moved the run is about a wait that is over
        if (_host.PrepareTutorialSituation(step.situation.name, step.situation.argument) || version != _version) {
            return {};
        }
        String message = Format("Tutorial '{}', step '{}': the game could not prepare the situation '{}'", tutorial.id.ToStringView(), step.id.ToStringView(), step.situation.name.ToStringView());
        LOG_ERROR("{}", message);
        Stop();
        return std::unexpected(TutorialError{TutorialStatus::situation_failed, std::move(message)});
    }

    void TutorialRunner::Activate(const Context* context) {
        _progress.MarkSeen({}, _tutorial->id.ToStringView(), _tutorial->steps[_step].id.ToStringView());
        _text.Refresh(_tutorial->steps[_step], context);
        SetPhase(TutorialPhase::Active);
    }

    void TutorialRunner::Finish(TutorialRecordState state) {
        _progress.Finish({}, _tutorial->id.ToStringView(), state);
        EndRun();
    }

    void TutorialRunner::EndRun() {
        _deliveries.Close();
        _tutorial = nullptr;
        _step = 0;
        SetPhase(TutorialPhase::Idle);
    }

    void TutorialRunner::SetPhase(TutorialPhase phase) {
        if (phase != TutorialPhase::Active) {
            _text.Clear();
        }
        _phase = phase;
        ++_version;
    }

}  // namespace BECore
