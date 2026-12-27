#include "BindingRunner.h"

#include <BECore/Values/Effects/EffectProgram.h>
#include <EASTL/algorithm.h>
#include <Events/EventsByName.h>
#include <bit>

namespace BECore {

    /// Keeps the runner alive while it calls out, so that a call may drop its owner
    class BindingRunner::Hold {
    public:
        explicit Hold(BindingRunner& runner) : _runner(&runner) {
            ++runner._holds;
        }

        // The count goes down here and the reference with the member, after: the last one destroys the runner
        ~Hold() {
            --_runner->_holds;
        }

        Hold(const Hold&) = delete;
        Hold& operator=(const Hold&) = delete;
        Hold(Hold&&) = delete;
        Hold& operator=(Hold&&) = delete;

    private:
        IntrusivePtr<BindingRunner> _runner;
    };

    /// A level with no object may cost the host a walk of the whole scene, so one `Refresh` or `Update` asks for it once
    class BindingRunner::MissMemory {
    public:
        explicit MissMemory(BindingRunner& runner) : _runner(runner) {
            runner._missing = 0;
            runner._remembersMisses = true;
        }

        ~MissMemory() {
            _runner._remembersMisses = false;
        }

        MissMemory(const MissMemory&) = delete;
        MissMemory& operator=(const MissMemory&) = delete;
        MissMemory(MissMemory&&) = delete;
        MissMemory& operator=(MissMemory&&) = delete;

    private:
        BindingRunner& _runner;
    };

    struct BindingRunner::SourceRun {
        /// The one subscription of the source
        EventSubscriptions subscriptions;
        /// The bindings that answer it, in document order
        Vector<size_t> bindings;
        /// The object of an event member that was subscribed to
        const void* address = nullptr;
    };

    BindingRunner::BindingRunner(IntrusivePtr<const LinkedBindings> bindings, IBindingHost& host) : _bindings(std::move(bindings)), _host(&host) {
        _counts.resize(_bindings->bindings.size());
        _machines.resize(_bindings->machines.size());
        _sources.reserve(_bindings->sources.size());
        for (size_t i = 0; i < _bindings->sources.size(); ++i) {
            _sources.push_back(MakeUnique<SourceRun>());
        }
        for (size_t i = 0; i < _bindings->bindings.size(); ++i) {
            _sources[_bindings->bindings[i].source]->bindings.push_back(i);
        }
        for (size_t i = 0; i < _bindings->sources.size(); ++i) {
            if (_bindings->sources[i].member == nullptr) {
                Subscribe(i, {});
            }
        }
    }

    BindingRunner::~BindingRunner() = default;

    void BindingRunner::Subscribe(size_t source, TypedRef object) {
        const BindingSource& linked = _bindings->sources[source];
        SourceRun& run = *_sources[source];
        EventSubscriptions::Handler handler = [this, source](const EventView& event) { Deliver(source, event); };
        const auto subscribed =
            linked.member == nullptr ? run.subscriptions.Subscribe(linked.event->Name(), std::move(handler)) : run.subscriptions.Subscribe(object, linked.member->name, std::move(handler));
        if (!subscribed.has_value()) {
            LOG_ERROR("Bindings '{}': {}", _bindings->documentName, subscribed.error().message);
            return;
        }
        run.address = object.Address();
    }

    void BindingRunner::Refresh() {
        if (_holds > 0 || IsStopped()) {
            return;
        }
        const MissMemory memory(*this);
        for (size_t i = 0; i < _sources.size(); ++i) {
            const BindingSource& linked = _bindings->sources[i];
            if (linked.member == nullptr) {
                continue;
            }
            TypedRef object = FindLevel(linked.object.level);
            if (object) {
                object = TypedRef{static_cast<char*>(object.Address()) + linked.object.offset, linked.object.type, object.isConst};
            }
            SourceRun& run = *_sources[i];
            if (object && !object.isConst && object.Address() == run.address && run.subscriptions.LiveCount() > 0) {
                continue;
            }
            run.subscriptions.UnsubscribeAll();
            if (!object) {
                continue;
            }
            if (object.isConst) {
                if (FirstWarning(&linked)) {
                    LOG_WARNING("Bindings '{}': the event '{}' of the level '{}' is not listened to: a subscription changes the object, and it is const", _bindings->documentName, linked.member->name,
                                _bindings->levels.Levels()[linked.object.level].name);
                }
                continue;
            }
            Subscribe(i, object);
        }
    }

    void BindingRunner::Inherit(const BindingRunner& older) {
        for (size_t i = 0; i < older._machines.size(); ++i) {
            const MachineRun& from = older._machines[i];
            if (from.started) {
                const LinkedMachine& linked = older._bindings->machines[i];
                Resume(linked.id, linked.states[from.state].id, from.transitions, from.ignored);
            }
        }
    }

    void BindingRunner::Resume(PoolString machine, PoolString state, uint64_t transitions, uint64_t ignored) {
        const Vector<LinkedMachine>& machines = _bindings->machines;
        const auto linked = eastl::find_if(machines.begin(), machines.end(), [machine](const LinkedMachine& candidate) { return candidate.id == machine; });
        if (linked == machines.end()) {
            return;
        }
        const auto found = eastl::find_if(linked->states.begin(), linked->states.end(), [state](const LinkedState& candidate) { return candidate.id == state; });
        if (found != linked->states.end()) {
            _machines[static_cast<size_t>(linked - machines.begin())] =
                MachineRun{.state = static_cast<size_t>(found - linked->states.begin()), .transitions = transitions, .ignored = ignored, .started = true};
        }
    }

    void BindingRunner::Detach() {
        _host = nullptr;
        for (const UniquePtr<SourceRun>& run : _sources) {
            run->subscriptions.UnsubscribeAll();
        }
    }

    bool BindingRunner::IsStopped() const {
        // The count first: a host that dropped the runner without `Detach` may be gone itself
        return _host == nullptr || static_cast<uint32_t>(GetRefCount()) <= _holds || !_host->IsAlive();
    }

    bool BindingRunner::GoesOn(size_t source) const {
        // A stopped runner has no host to ask
        return !IsStopped() && (_bindings->sources[source].member == nullptr || _sources[source]->subscriptions.LiveCount() > 0) && _host->CountsEvents();
    }

    TypedRef BindingRunner::FindLevel(LevelIndex level) {
        if (_remembersMisses && (_missing & LevelBit(level)) != 0) {
            return {};
        }
        const TypedRef object = _host->FindLevel(level);
        if (!object) {
            _missing = static_cast<LevelMask>(_missing | LevelBit(level));
            return {};
        }
        const ContextLevel& declared = _bindings->levels.Levels()[level];
        const TypedRef base = object.Base(*declared.type);
        if (!base && (_mistyped & LevelBit(level)) == 0) {
            _mistyped = static_cast<LevelMask>(_mistyped | LevelBit(level));
            LOG_WARNING("Bindings '{}': level '{}': the object is a '{}', which is not a '{}', so the level counts as having none", _bindings->documentName, declared.name, object.type->Name(),
                        declared.type->Name());
        }
        if (!base) {
            _missing = static_cast<LevelMask>(_missing | LevelBit(level));
        }
        return base;
    }

    bool BindingRunner::FirstWarning(const void* subject) {
        if (_warned.contains(subject)) {
            return false;
        }
        _warned.insert(subject);
        return true;
    }

    bool BindingRunner::Gather(LevelMask levels, const EventView* event, const String& rule, Context& context, LevelMask& constant) {
        const LevelIndex eventLevel = _bindings->EventLevel();
        const bool readsEvent = (levels & LevelBit(eventLevel)) != 0;
        for (unsigned bits = levels & ~LevelBit(eventLevel); bits != 0; bits &= bits - 1) {
            const auto level = static_cast<LevelIndex>(std::countr_zero(bits));
            const TypedRef object = FindLevel(level);
            if (!object) {
                if (FirstWarning(&rule)) {
                    LOG_WARNING("Bindings '{}': {}: skipped, there is no object at the level '{}'", _bindings->documentName, rule, _bindings->levels.Levels()[level].name);
                }
                return false;
            }
            context.Set(level, object);
            if (object.isConst) {
                constant = static_cast<LevelMask>(constant | LevelBit(level));
            }
        }
        if (readsEvent && event != nullptr) {
            // Read only, as every level of this context is
            context.Set(eventLevel, TypedRef{const_cast<void*>(event->Address()), &event->Type(), true});
        }
        return true;
    }

    BindingOutcome BindingRunner::Perform(const Value<bool>& when, const BindingCall& call, const String& rule, const EventView* event) {
        Context context;
        LevelMask constant = 0;
        if (!Gather(static_cast<LevelMask>(when.Reads() | call.reads), event, rule, context, constant)) {
            return BindingOutcome::Skipped;
        }
        if (!when.Evaluate(context)) {
            return BindingOutcome::NotHeld;
        }
        if ((constant & LevelBit(call.target.level)) != 0 && !call.method->isConst) {
            // Not `&rule`, which is the once of a level with no object
            if (FirstWarning(&call)) {
                LOG_WARNING("Bindings '{}': {}: skipped, the method '{}' changes its object, and the object of the level '{}' is const", _bindings->documentName, rule, call.method->name,
                            _bindings->levels.Levels()[call.target.level].name);
            }
            return BindingOutcome::Skipped;
        }
        Array<RegisterImage, kMaxBindingArguments> images;
        Array<const void*, kMaxBindingArguments> arguments{};
        for (size_t i = 0; i < call.arguments.size(); ++i) {
            const BindingArgument& argument = call.arguments[i];
            if (argument.field.has_value()) {
                arguments[i] = static_cast<const char*>(context.Object(argument.field->level)) + argument.field->offset;
            } else {
                argument.value.Evaluate(context, images[i]);
                arguments[i] = images[i].bytes.data();
            }
        }
        // The address came from the host as that of a `TypedRef`, which is not const, and a const object gets const methods only
        auto* object = static_cast<char*>(const_cast<void*>(context.Object(call.target.level))) + call.target.offset;
        const bool remembered = std::exchange(_remembersMisses, false);
        call.method->invokeValues(object, arguments.data());
        _remembersMisses = remembered;
        _missing = 0;
        return BindingOutcome::Called;
    }

    void BindingRunner::Deliver(size_t source, const EventView& event) {
        if (IsStopped() || !_host->CountsEvents()) {
            return;
        }
        if (_depth >= kMaxBindingDepth) {
            if (!_depthReported) {
                _depthReported = true;
                LOG_ERROR("Bindings '{}': an event is dropped, {} deliveries are inside one another: a call emits an event that leads back to it", _bindings->documentName, _depth);
            }
            return;
        }
        const Hold hold(*this);
        ++_depth;
        for (const size_t index : _sources[source]->bindings) {
            if (!GoesOn(source)) {
                break;
            }
            const LinkedBinding& binding = _bindings->bindings[index];
            switch (Perform(binding.when, binding.call, binding.name, &event)) {
                case BindingOutcome::Called:
                    ++_counts[index].calls;
                    break;
                case BindingOutcome::Skipped:
                    ++_counts[index].skips;
                    break;
                case BindingOutcome::NotHeld:
                    break;
            }
        }
        for (size_t machine = 0; machine < _machines.size() && GoesOn(source); ++machine) {
            Offer(machine, source, event);
        }
        --_depth;
    }

    bool BindingRunner::Update() {
        if (_holds > 0) {
            return false;
        }
        const Hold hold(*this);
        // After the hold, so that it ends while the runner is still there
        const MissMemory memory(*this);
        for (size_t machine = 0; machine < _machines.size() && !IsStopped() && _host->CountsEvents(); ++machine) {
            if (_machines[machine].started) {
                Poll(machine);
            } else {
                Start(machine);
            }
        }
        return std::exchange(_moved, false);
    }

    BindingMachineStatus BindingRunner::MachineStatus(size_t machine) const {
        const MachineRun& run = _machines[machine];
        const PoolString state = run.started ? _bindings->machines[machine].states[run.state].id : PoolString();
        return BindingMachineStatus{run.started, state, run.transitions, run.ignored};
    }

    bool BindingRunner::Holds(const LinkedTransition& transition, const EventView* event) {
        Context context;
        LevelMask constant = 0;
        return Gather(transition.when.Reads(), event, transition.name, context, constant) && transition.when.Evaluate(context);
    }

    void BindingRunner::Start(size_t machine) {
        const LinkedMachine& linked = _bindings->machines[machine];
        for (unsigned bits = linked.reads; bits != 0; bits &= bits - 1) {
            // A level that is not there yet is what the start waits for, so nothing is warned about
            if (!FindLevel(static_cast<LevelIndex>(std::countr_zero(bits)))) {
                return;
            }
        }
        _machines[machine].started = true;
        Enter(machine, linked.initial);
    }

    void BindingRunner::Poll(size_t machine) {
        for (const LinkedTransition& transition : _bindings->machines[machine].states[_machines[machine].state].transitions) {
            if (!transition.source.has_value() && Holds(transition, nullptr)) {
                Take(machine, transition.target);
                return;
            }
        }
    }

    void BindingRunner::Offer(size_t machine, size_t source, const EventView& event) {
        MachineRun& run = _machines[machine];
        if (!run.started) {
            return;
        }
        const LinkedMachine& linked = _bindings->machines[machine];
        const LinkedState& state = linked.states[run.state];
        for (const LinkedTransition& transition : state.transitions) {
            if (!transition.source.has_value() || *transition.source != source) {
                continue;
            }
            if (run.leaving) {
                ++run.ignored;
                if (FirstWarning(&linked)) {
                    LOG_WARNING("Bindings '{}': {}: an event is ignored, it arrived while the machine was leaving the state '{}'", _bindings->documentName, linked.name, state.id.ToStringView());
                }
                return;
            }
            if (Holds(transition, &event)) {
                Take(machine, transition.target);
                return;
            }
        }
    }

    void BindingRunner::Take(size_t machine, size_t target) {
        MachineRun& run = _machines[machine];
        run.leaving = true;
        for (const LinkedAction& action : _bindings->machines[machine].states[run.state].exit) {
            if (IsStopped()) {
                break;
            }
            Perform(action.when, action.call, action.name, nullptr);
        }
        run.leaving = false;
        if (IsStopped()) {
            return;
        }
        ++run.transitions;
        Enter(machine, target);
    }

    void BindingRunner::Enter(size_t machine, size_t state) {
        MachineRun& run = _machines[machine];
        // Before the actions, so that an event one of them emits finds the machine in the state it is entering
        run.state = state;
        _moved = true;
        if (_host != nullptr) {
            _host->OnStateEntered(machine);
        }
        const uint64_t entry = run.transitions;
        for (const LinkedAction& action : _bindings->machines[machine].states[state].enter) {
            // An event of an earlier action may have moved the machine on, and the rest belongs to a state it has left
            if (IsStopped() || run.transitions != entry) {
                return;
            }
            Perform(action.when, action.call, action.name, nullptr);
        }
    }

}  // namespace BECore
