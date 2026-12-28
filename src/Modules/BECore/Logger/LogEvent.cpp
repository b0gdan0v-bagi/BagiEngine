#include "LogEvent.h"

#include <BECore/Logger/LogRingBuffer.h>

namespace BECore {

    void LogEvent::Emit(LogLevel level, StringView message, LogSite site) {
        LogRingBuffer<>::GetGlobal().TryPush(level, message, site);
    }

    void LogEvent::Flush() {
        BE_PROFILE_SCOPE("Log flush");
        LogRingBuffer<>& ring = LogRingBuffer<>::GetGlobal();
        ring.Drain([](const LogEntry& entry) { EventBase<LogEvent>::Emit(entry.level, StringView{entry.message, entry.messageLength}, entry.site); });
        if (const size_t lost = ring.TakeNewlyDropped(); lost > 0) {
            // To the subscribers directly: through the ring the warning could be lost as well
            const String message = Format("Log lines lost because the log buffer was full: {}", lost);
            EventBase<LogEvent>::Emit(LogLevel::Warning, StringView{message.data(), message.size()}, BE_LOG_SITE);
        }
    }

}  // namespace BECore
