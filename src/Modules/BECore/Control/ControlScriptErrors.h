#pragma once

#include <BECore/Types/Types.h>

namespace BECore {

    class ControlLog;

    /// Most messages one answer carries, the newest ones
    inline constexpr size_t kMaxAnswerScriptErrors = 5;

    /// Longest message of an answer, in bytes
    inline constexpr size_t kMaxScriptErrorBytes = 300;

    /**
     * @brief Tells the client that moved the app what failed in its scripts, inside the answer it waits for anyway
     *
     * @p response is the whole text of a successful answer. When its result is an object and @p log holds lines of Error level and above of the
     * log category @p category from @p mark on, the result gets `scriptErrors`, the first line of each, oldest first, and `moreScriptErrors`, how many
     * older ones are left out. With none the text stays as it was. @p mark moves past the lines looked at, so a line is told once; a result that
     * is no object leaves it. Flushes the log first: an error of this very call is in its answer. Main thread
     */
    void AppendScriptErrors(String& response, const ControlLog& log, StringView category, uint64_t& mark);

    /// Whether @p log holds such a line from @p mark on; flushes the log first and moves no client's mark. Main thread
    [[nodiscard]] bool HasScriptErrors(const ControlLog& log, StringView category, uint64_t mark);

}  // namespace BECore
