#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <Events/EventsByName.h>
#include <cstddef>

namespace BECore {

    struct TutorialDefinition;

    /**
     * @brief The deliveries of the events a running tutorial names, held in the order they came until a wait takes one or drops them (`Tutorial/CLAUDE.md`, "Events")
     *
     * A delivery only records: it decides nothing and calls nobody, and allocates nothing. Of one event a bounded number is held, and more are dropped. One thread, the events' own.
     */
    class TutorialDeliveries {
    public:
        /// Ends what was listened to before and subscribes once to each event a step of @p tutorial names
        void Listen(const TutorialDefinition& tutorial);

        /// Ends the subscriptions and drops what is held
        void Close();

        [[nodiscard]] bool Has(PoolString event) const;

        /// Takes the earliest held delivery of @p event, and drops those that came before it
        void Take(PoolString event);

        void Drop();

        /// A delivery was taken and nothing has been dropped since: what is held came after it, and the next wait may hear it however late it looks first
        [[nodiscard]] bool FollowsTaken() const {
            return _followsTaken;
        }

        /// The events listened to
        [[nodiscard]] size_t GetEventCount() const {
            return _events.size();
        }

    private:
        void ListenTo(PoolString event);
        void Record(PoolString event);

        Vector<PoolString> _events;
        Vector<PoolString> _held;
        bool _followsTaken = false;
        // Last, so it ends before what its handlers write
        EventSubscriptions _subscriptions;
    };

}  // namespace BECore
