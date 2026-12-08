#pragma once

#include <BECore/Logger/LogHistory.h>
#include <BECore/Logger/LogLevel.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /// The longest filter text the panel takes
    inline constexpr size_t kMaxConsoleFilterLength = 128;

    /// A bit per LogLevel, all set
    inline constexpr uint32_t kAllLogLevels = (1U << EnumUtils<LogLevel>::Count()) - 1U;

    /// The bit of @p level in ConsoleLogFilter::levelMask
    constexpr uint32_t LogLevelBit(LogLevel level) {
        return 1U << static_cast<uint32_t>(level);
    }

    /// Which lines of a LogHistory the Console lists. Whoever changes a field bumps `revision`, so the view knows to rebuild.
    struct ConsoleLogFilter {
        uint32_t levelMask = kAllLogLevels;
        Optional<uint16_t> category;  ///< an index of LogHistory::GetCategoryName; none: every category
        String text;                  ///< at most kMaxConsoleFilterLength characters; empty matches every line
        uint64_t revision = 0;

        /// The level is on, the category is the wanted one and the message holds `text` (ASCII case-insensitive)
        [[nodiscard]] bool Matches(const LogRecord& record) const;
    };

    /**
     * @brief The rows the Console draws: the indices (for LogHistory::At) of the records that pass a filter.
     *
     * Pure, no ImGui context. The list is a member so it keeps its capacity, and a steady frame does no work. Lines added to or dropped
     * from the history move the list: only the records not looked at yet are filtered. Another history object, filter revision or pause
     * state filters every record again.
     *
     * A pause freezes the view: lines that arrive after it are not listed, and the history goes on behind it. A line the history
     * drops while paused leaves the rows too, since a row is an index into the history.
     */
    class ConsoleLogView {
    public:
        void Update(const LogHistory& history, const ConsoleLogFilter& filter, bool paused);

        /// Oldest first; valid until the next Update
        [[nodiscard]] const Vector<uint32_t>& GetRows() const {
            return _rows;
        }

        /// How many times Update filtered every record again
        [[nodiscard]] uint32_t GetRebuildCount() const {
            return _rebuildCount;
        }

    private:
        void FollowHistory(uint64_t firstSequence);

        Vector<uint32_t> _rows;
        const LogHistory* _history = nullptr;  ///< only compared: the history of the last Update
        uint64_t _historyVersion = 0;
        uint64_t _firstSequence = 0;  ///< the sequence of the record that row index 0 points at
        uint64_t _scannedEnd = 0;     ///< the first sequence the filter has not looked at
        uint64_t _filterRevision = 0;
        uint64_t _pauseSequence = 0;  ///< while paused: the sequence the history had when the pause began
        bool _paused = false;
        uint32_t _rebuildCount = 0;
    };

    /// Writes the window title text of the Console into @p out: "Console (3 errors, 5 warnings)" (a level with no lines is left out,
    /// Fatal counts as an error). The id after `###` is added by whoever opens the window, so it holds when the counts change.
    void FormatConsoleTitle(const LogHistory& history, String& out);

}  // namespace BECore
