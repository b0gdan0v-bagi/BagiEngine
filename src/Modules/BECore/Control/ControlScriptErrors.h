#pragma once

#include <BECore/Types/Types.h>

namespace BECore {

    class ControlLog;

    /// Most messages of a kind (errors, warnings) one answer carries, the newest ones
    inline constexpr size_t kMaxAnswerScriptErrors = 5;

    /// Longest message of an answer, in bytes
    inline constexpr size_t kMaxScriptErrorBytes = 300;

    /**
     * @brief Tells the client that moved the app what failed or warned in its scripts, inside the answer it waits for anyway
     *
     * @p response is the whole text of a successful answer. When its result is an object, the lines of the log category @p category that @p log
     * holds from @p mark on are added to it: those of Error level and above as `scriptErrors`, those of Warning level as `scriptWarnings`, the
     * first line of each, oldest first, with `moreScriptErrors` and `moreScriptWarnings` counting the older ones left out. With none the text stays
     * as it was. @p mark moves past the lines looked at, so a line is told once; a result that is no object leaves it. Flushes the log first: a
     * line of this very call is in its answer. Main thread
     */
    void AppendScriptErrors(String& response, const ControlLog& log, StringView category, uint64_t& mark);

    /// Whether @p log holds an error line of @p category from @p mark on (a warning is none); flushes the log first and moves no client's mark. Main thread
    [[nodiscard]] bool HasScriptErrors(const ControlLog& log, StringView category, uint64_t mark);

}  // namespace BECore
