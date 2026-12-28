#pragma once

#include <BECore/Bindings/LinkedBindings.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Reflection/TypedRef.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Values/Context.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    class EventView;

    /// How many deliveries of one runner may be inside one another: without a bound a call that emits the event it answers would never return
    inline constexpr uint32_t kMaxBindingDepth = 8;

    /// What a `BindingRunner` asks of whoever owns it
    class IBindingHost {
    public:
        /// The object of the level now, of the level's declared type or of one derived from it; empty while there is none. Asked at every use and never kept, but for the runner's memory
        /// of a miss within one `Refresh` or `Update`
        [[nodiscard]] virtual TypedRef FindLevel(LevelIndex level) = 0;

        /// False while events are to be ignored
        [[nodiscard]] virtual bool CountsEvents() const = 0;

        /// False once the host has left the place it ran in, though it has not called `Detach` yet: the runner calls nothing more, not even the rest of a transition
        [[nodiscard]] virtual bool IsAlive() const {
            return true;
        }

        /// A machine, a position in `LinkedBindings::machines`, has just entered a state, also by an event that no update follows. Only for taking note: call nothing of the runner but its readers
        virtual void OnStateEntered(size_t /*machine*/) {}

    protected:
        ~IBindingHost() = default;
    };

    /// What a rule did when it was asked to call: `Skipped` when it could not (an object was missing or const), `NotHeld` when its condition was false
    CORE_ENUM(BindingOutcome, uint8_t, Called, NotHeld, Skipped)

    /// What became of one binding since the runner was made
    struct BindingCounts {
        uint64_t calls = 0;
        /// Deliveries that could not call: an object was missing, or the method changes an object that is const
        uint64_t skips = 0;
    };

    /// Where one state machine is
    struct BindingMachineStatus {
        /// False until an update found an object at every level the machine reads or calls
        bool started = false;
        /// The id of the current state; empty before the start
        PoolString state;
        /// How many transitions it took; the start is none
        uint64_t transitions = 0;
        /// The events it would have been offered while it was leaving a state
        uint64_t ignored = 0;
    };

    /**
     * @brief Runs linked bindings: subscribes to their events, calls their methods and moves their state machines (`Bindings/CLAUDE.md`, "The runtime")
     *
     * Make it with `New`. The host outlives the runner or calls `Detach` first. A call made by the runner may do both of these and may destroy any object of a level:
     * the runner stays alive until the delivery returns and touches nothing that is gone. A runner nobody holds any more calls nothing. One thread only.
     */
    class BindingRunner : public RefCounted {
    public:
        /// Subscribes to the global events; those of objects wait for `Refresh`
        BindingRunner(IntrusivePtr<const LinkedBindings> bindings, IBindingHost& host);
        ~BindingRunner() override;

        /**
         * @brief Follows the objects whose events the bindings answer: subscribes when one appears, and again when it is at another address or took the subscription with it
         *
         * For the owner to call between deliveries; from inside a call of this runner it does nothing, since a connection made or ended there changes whom the running event still reaches.
         */
        void Refresh();

        /**
         * @brief Starts every machine whose objects are there, or else takes at most one of its transitions that have no `on`
         *
         * True when a machine started or took a transition since the last update, one that an event caused included: the owner asks for another frame then, since the state it
         * is in now was not polled yet. For the owner to call between deliveries; from inside a call of this runner it does nothing.
         */
        bool Update();

        /**
         * @brief Takes over where the machines of @p older are, for a document that was read again: a machine that has started there, in a state this one has too, goes on
         * from it and runs no enter action, so what a state did to the game is not done twice. Every other machine starts as a new one. The counts of the bindings stay behind
         *
         * Before the first `Update`.
         */
        void Inherit(const BindingRunner& older);

        /**
         * @brief Puts the machine @p machine into the state @p state as one that has started, with these counts: no enter action runs and the host is not told
         *
         * A machine or a state the bindings do not have changes nothing. For the owner to call between deliveries.
         */
        void Resume(PoolString machine, PoolString state, uint64_t transitions, uint64_t ignored);

        /// Ends every subscription and forgets the host; nothing is called afterwards, not even by a delivery that is running
        void Detach();

        [[nodiscard]] const LinkedBindings& Bindings() const {
            return *_bindings;
        }

        /// @p binding is a position in `LinkedBindings::bindings`
        [[nodiscard]] const BindingCounts& Counts(size_t binding) const {
            return _counts[binding];
        }

        /// @p machine is a position in `LinkedBindings::machines`
        [[nodiscard]] BindingMachineStatus MachineStatus(size_t machine) const;

    private:
        class Hold;
        class MissMemory;
        struct SourceRun;

        struct MachineRun {
            /// The position of the current state; means something once `started`
            size_t state = 0;
            uint64_t transitions = 0;
            uint64_t ignored = 0;
            bool started = false;
            /// The exit actions of the current state are running
            bool leaving = false;
        };

        /// True once nothing is to be called any more: detached, the only references left are those of the calls on the stack, or the host is no longer alive
        [[nodiscard]] bool IsStopped() const;
        /// Whether the delivery of source @p source may do one more thing: the payload may belong to the source's object, so it ends with that object
        [[nodiscard]] bool GoesOn(size_t source) const;

        /// The object of the level as its declared type
        [[nodiscard]] TypedRef FindLevel(LevelIndex level);
        void Subscribe(size_t source, TypedRef object);
        void Deliver(size_t source, const EventView& event);

        /**
         * @brief Puts into @p context the object of every level of @p levels, and @p event at the level `event`; @p constant gets the levels whose object is const
         *
         * False when a level has no object: @p rule, the name of what needs it, is then warned about once.
         */
        [[nodiscard]] bool Gather(LevelMask levels, const EventView* event, const String& rule, Context& context, LevelMask& constant);

        /// Makes @p call when its objects are there and @p when holds; @p event is the delivered event, null outside a delivery
        BindingOutcome Perform(const Value<bool>& when, const BindingCall& call, const String& rule, const EventView* event);

        [[nodiscard]] bool Holds(const LinkedTransition& transition, const EventView* event);
        /// Enters the initial state when every level of the machine has an object
        void Start(size_t machine);
        /// Takes the first transition of the current state that has no `on` and applies
        void Poll(size_t machine);
        /// Gives the delivered event to the machine, which takes at most one transition for it
        void Offer(size_t machine, size_t source, const EventView& event);
        void Take(size_t machine, size_t target);
        void Enter(size_t machine, size_t state);

        /// True the first time it is asked about @p subject, a part of the linked bindings, which never moves
        [[nodiscard]] bool FirstWarning(const void* subject);

        IntrusivePtr<const LinkedBindings> _bindings;
        IBindingHost* _host;
        /// One per source, in the order of `LinkedBindings::sources`
        Vector<UniquePtr<SourceRun>> _sources;
        /// One per binding
        Vector<BindingCounts> _counts;
        /// One per machine
        Vector<MachineRun> _machines;
        HashSet<const void*> _warned;
        /// The levels whose object was of another type and has been warned about
        LevelMask _mistyped = 0;
        /// The levels found without an object since the running `Refresh` or `Update` began or last called a method
        LevelMask _missing = 0;
        /// Off outside `Refresh` and `Update` and while a method is called: the object may have appeared since, so the host is asked again
        bool _remembersMisses = false;
        uint32_t _depth = 0;
        /// The references the runner holds on itself while it calls out
        uint32_t _holds = 0;
        bool _depthReported = false;
        /// A machine entered a state since the last update said so
        bool _moved = false;
    };

}  // namespace BECore
