#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <Widgets/Terminal/TerminalScreen.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /// Where the colour of a run comes from. The default colours stay symbolic: the view does not know the palette, and a reversed cell with
    /// default colours has the default background as its text colour.
    CORE_ENUM(TerminalPaintSource, uint8_t, Rgb, DefaultForeground, DefaultBackground)

    struct TerminalPaint {
        uint8_t r = 0;
        uint8_t g = 0;
        uint8_t b = 0;
        TerminalPaintSource source = TerminalPaintSource::DefaultForeground;

        friend bool operator==(const TerminalPaint&, const TerminalPaint&) = default;
    };

    /// Adjacent cells of one row with the same colours and attributes, drawn as one rectangle and one piece of text
    struct TerminalRun {
        uint16_t col = 0;
        uint16_t cellCount = 0;  ///< cells covered, a wide character counting two
        TerminalPaint fg;        ///< reverse video already applied
        TerminalPaint bg;
        uint8_t attributes = 0;   ///< kTerminalAttr* bits except reverse
        uint32_t textOffset = 0;  ///< into the text of the row
        uint32_t textBytes = 0;
    };

    /// One visible row: its runs left to right, and the text they point into
    struct TerminalRowView {
        Span<const TerminalRun> runs;
        StringView text;
    };

    struct TerminalViewCursor {
        uint16_t row = 0;
        uint16_t col = 0;
        bool visible = false;  ///< the program shows it and the view is not scrolled up
        bool blink = true;
    };

    /**
     * @brief The rows a terminal panel draws: the cells of a TerminalScreen (and, scrolled up, of its scrollback) as runs per row.
     *
     * No ImGui. A row is rebuilt only when what it shows changed: its revision, its source (a screen row, or a scrollback line after the
     * offset moved) or the size of the screen. A steady `Update` rebuilds nothing and allocates nothing; the vectors keep their capacity.
     * Valid until the next `Update`.
     *
     * Runs: a blank cell with the default background and no underline or strike makes no run, so a row of spaces has none and a space
     * between two words splits them into two runs (text sits at `col` times the cell width either way).
     */
    class TerminalView {
    public:
        /**
         * @param scrollOffset how many lines the view is scrolled back, 0 following the screen. Clamped to the scrollback, and 0 on the
         * alternate screen, which has none. `GetScrollOffset` tells the value used.
         */
        void Update(const TerminalScreen& screen, uint32_t scrollOffset);

        [[nodiscard]] uint16_t GetRowCount() const {
            return static_cast<uint16_t>(_rows.size());
        }

        [[nodiscard]] TerminalRowView GetRow(uint16_t row) const;

        [[nodiscard]] uint32_t GetScrollOffset() const {
            return _scrollOffset;
        }

        [[nodiscard]] const TerminalViewCursor& GetCursor() const {
            return _cursor;
        }

        /// How many rows the last Update built again
        [[nodiscard]] uint32_t GetRebuiltRowCount() const {
            return _rebuiltRows;
        }

    private:
        struct Row {
            Vector<TerminalRun> runs;
            String text;
            bool valid = false;
            bool fromScrollback = false;
            uint32_t index = 0;  ///< the screen row, or the scrollback line counted back from the newest
            uint64_t revision = 0;
        };

        void Rebuild(Row& row, Span<const TerminalCell> cells);

        Vector<Row> _rows;
        Vector<TerminalCell> _cellBuffer;
        const TerminalScreen* _screen = nullptr;  ///< only compared: the screen of the last Update
        uint16_t _cols = 0;
        uint32_t _scrollOffset = 0;
        uint32_t _rebuiltRows = 0;
        TerminalViewCursor _cursor;
    };

}  // namespace BECore
