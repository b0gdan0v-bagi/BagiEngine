#pragma once

// A subscriber to AnimationEvents::ClipEvent that keeps what it heard, for the tests of named events and nested clips.

#include <BECore/Clips/ClipEvents.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <Events/SubscriptionHolder.h>

namespace BECore::Tests {

    struct HeardEvent {
        PoolString name;
        float value = 0.0f;
        PoolString clip;
        PoolString node;
    };

    class EventLog : public SubscriptionHolder {
    public:
        EventLog() {
            Subscribe<AnimationEvents::ClipEvent, &EventLog::OnEvent>(this);
        }

        [[nodiscard]] size_t Count(PoolString name) const {
            size_t count = 0;
            for (const HeardEvent& heard : heard) {
                count += heard.name == name ? 1 : 0;
            }
            return count;
        }

        Vector<HeardEvent> heard;
        /// Runs inside the event, so a case can stop the clip that is sending it
        MoveOnlyFunction<void()> then;

    private:
        void OnEvent(const AnimationEvents::ClipEvent& event) {
            heard.push_back({event.name, event.value, event.clip, event.node});
            if (then) {
                then();
            }
        }
    };

}  // namespace BECore::Tests
