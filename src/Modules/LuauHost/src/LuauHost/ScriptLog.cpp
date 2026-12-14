#include "ScriptLog.h"

namespace BECore {

    namespace {

        constexpr StringView kModuleCategory = "LuauHost";

    }  // namespace

    ScriptLog::ScriptLog() : _history(kCapacity) {
        Subscribe<LogEvent, &ScriptLog::OnLogEvent>(this);
    }

    void ScriptLog::OnLogEvent(const LogEvent& event) {
        if (event.site.file == nullptr || LogCategoryOfFile(event.site.file) != kModuleCategory) {
            return;
        }
        // No answer shows the time of a line
        _history.Add(event.level, event.message, event.site, {});
    }

}  // namespace BECore
