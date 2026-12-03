#include "TutorialDeliveries.h"

#include <BECore/Tutorial/TutorialData.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        /// The deliveries of one event held at once: more than one frame's worth of steps could take
        constexpr ptrdiff_t kMaxHeldPerEvent = 16;

    }  // namespace

    void TutorialDeliveries::Listen(const TutorialDefinition& tutorial) {
        Close();
        for (const TutorialStep& step : tutorial.steps) {
            ListenTo(step.startEvent);
            ListenTo(step.doneEvent);
        }
        _held.reserve(_events.size() * kMaxHeldPerEvent);
    }

    void TutorialDeliveries::Close() {
        _subscriptions.UnsubscribeAll();
        _events.clear();
        Drop();
    }

    bool TutorialDeliveries::Has(PoolString event) const {
        return eastl::find(_held.begin(), _held.end(), event) != _held.end();
    }

    void TutorialDeliveries::Take(PoolString event) {
        const auto taken = eastl::find(_held.begin(), _held.end(), event);
        ASSERT(taken != _held.end(), "TutorialDeliveries: only a held delivery is taken");
        if (taken != _held.end()) {
            _held.erase(_held.begin(), taken + 1);
            _followsTaken = true;
        }
    }

    void TutorialDeliveries::Drop() {
        _held.clear();
        _followsTaken = false;
    }

    void TutorialDeliveries::ListenTo(PoolString event) {
        if (event.Empty() || eastl::find(_events.begin(), _events.end(), event) != _events.end()) {
            return;
        }
        [[maybe_unused]] const auto subscribed = _subscriptions.Subscribe(event.ToStringView(), [this, event](const EventView&) { Record(event); });
        ASSERT(subscribed.has_value(), "TutorialDeliveries: a step names no event, so the library did not pass the loader's checks");
        _events.push_back(event);
    }

    void TutorialDeliveries::Record(PoolString event) {
        // The room `Listen` reserved holds every event at its bound, so a delivery allocates nothing
        if (eastl::count(_held.begin(), _held.end(), event) < kMaxHeldPerEvent) {
            _held.push_back(event);
        }
    }

}  // namespace BECore
