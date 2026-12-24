#include "ScriptLog.h"

namespace BECore {

    ScriptLog::ScriptLog() : _history(kCapacity) {
        Subscribe<LogEvent, &ScriptLog::OnLogEvent>(this);
    }

    void ScriptLog::OnLogEvent(const LogEvent& event) {
        if (event.site.file == nullptr || LogCategoryOfFile(event.site.file) != kCategory) {
            return;
        }
        // No answer shows the time of a line
        _history.Add(event.level, event.message, event.site, {});
    }

}  // namespace BECore
