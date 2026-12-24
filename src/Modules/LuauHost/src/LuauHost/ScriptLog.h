#pragma once

#include <BECore/Logger/LogEvent.h>
#include <BECore/Logger/LogHistory.h>
#include <BECore/RefCounted/RefCounted.h>
#include <Events/SubscriptionHolder.h>
#include <cstddef>

namespace BECore {

    /**
     * @brief The last lines the module LuauHost logged, of every level: script `print`, script errors, refused reloads
     *
     * Subscribes to LogEvent itself, so it sees a line whatever the `minLevel` of the sinks, from its construction on. Main thread only,
     * where LogEvent::Flush() delivers; a line is seen once it has been flushed.
     */
    class ScriptLog final : public RefCountedNonAtomic, public SubscriptionHolder {
    public:
        /// The log category of this module's lines: what the log keeps, and the errors the control answers carry
        static constexpr StringView kCategory = "LuauHost";

        /// Lines kept, the oldest go first
        static constexpr size_t kCapacity = 512;

        ScriptLog();

        [[nodiscard]] const LogHistory& History() const {
            return _history;
        }

    private:
        void OnLogEvent(const LogEvent& event);

        LogHistory _history;
    };

}  // namespace BECore
