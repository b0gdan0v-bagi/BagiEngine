#pragma once

#include <BECore/Bindings/LinkedBindings.h>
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
        /// The object of the level now, of the level's declared type or of one derived from it; empty while there is none. Asked at every use and never kept
        [[nodiscard]] virtual TypedRef FindLevel(LevelIndex level) = 0;

        /// False while events are to be ignored
        [[nodiscard]] virtual bool CountsEvents() const = 0;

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

    /**
     * @brief Runs linked bindings: subscribes to their events and calls their methods (`Bindings/CLAUDE.md`, "The runtime")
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

        /// Ends every subscription and forgets the host; nothing is called afterwards, not even by a delivery that is running
        void Detach();

        [[nodiscard]] const LinkedBindings& Bindings() const {
            return *_bindings;
        }

        /// @p binding is a position in `LinkedBindings::bindings`
        [[nodiscard]] const BindingCounts& Counts(size_t binding) const {
            return _counts[binding];
        }

    private:
        class Hold;
        struct SourceRun;

        /// True once nothing is to be called any more: detached, or the only references left are those of the calls on the stack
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

        /// True the first time it is asked about @p subject, a part of the linked bindings, which never moves
        [[nodiscard]] bool FirstWarning(const void* subject);

        IntrusivePtr<const LinkedBindings> _bindings;
        IBindingHost* _host;
        /// One per source, in the order of `LinkedBindings::sources`
        Vector<UniquePtr<SourceRun>> _sources;
        /// One per binding
        Vector<BindingCounts> _counts;
        HashSet<const void*> _warned;
        /// The levels whose object was of another type and has been warned about
        LevelMask _mistyped = 0;
        uint32_t _depth = 0;
        /// The references the runner holds on itself while it calls out
        uint32_t _holds = 0;
        bool _depthReported = false;
    };

}  // namespace BECore
