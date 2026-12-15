#include "TerminalView.h"

#include <BECore/Text/Utf8.h>

namespace BECore {

    namespace {

        constexpr char32_t kBlank = U' ';

        TerminalPaint ToPaint(const TerminalColor& color, TerminalPaintSource defaultSource) {
            if (color.isDefault) {
                return {.source = defaultSource};
            }
            return {color.r, color.g, color.b, TerminalPaintSource::Rgb};
        }

        bool IsBlank(const TerminalCell& cell) {
            return cell.codepoint == 0 || cell.codepoint == kBlank;
        }

        struct CellLook {
            TerminalPaint fg;
            TerminalPaint bg;
            uint8_t attributes = 0;
        };

        CellLook LookOf(const TerminalCell& cell) {
            const TerminalPaint text = ToPaint(cell.fg, TerminalPaintSource::DefaultForeground);
            const TerminalPaint back = ToPaint(cell.bg, TerminalPaintSource::DefaultBackground);
            const uint8_t attributes = static_cast<uint8_t>(cell.attributes & ~kTerminalAttrReverse);
            if ((cell.attributes & kTerminalAttrReverse) != 0) {
                // A default colour moves with its paint: reversed default text is drawn in the background colour
                return {back, text, attributes};
            }
            return {text, back, attributes};
        }

        /// Nothing to draw: the blank is on the background of the panel
        bool DrawsNothing(const TerminalCell& cell, const CellLook& look) {
            constexpr uint8_t kLineAttributes = kTerminalAttrUnderline | kTerminalAttrStrike;
            return IsBlank(cell) && look.bg.source == TerminalPaintSource::DefaultBackground && (look.attributes & kLineAttributes) == 0;
        }

    }  // namespace

    void TerminalView::Update(const TerminalScreen& screen, uint32_t scrollOffset) {
        const uint16_t rowCount = screen.GetRows();
        const uint16_t cols = screen.GetCols();
        const bool allStale = _screen != &screen || _cols != cols || _rows.size() != rowCount;
        _screen = &screen;
        _cols = cols;
        if (_rows.size() != rowCount) {
            _rows.resize(rowCount);
        }
        if (allStale) {
            for (Row& row : _rows) {
                row.valid = false;
            }
        }
        if (_cellBuffer.size() != cols) {
            _cellBuffer.resize(cols);
        }

        _scrollOffset = screen.IsAlternateScreen() ? 0 : std::min(scrollOffset, screen.GetScrollbackCount());
        const uint64_t scrollbackRevision = screen.GetScrollbackRevision();

        _rebuiltRows = 0;
        for (uint16_t i = 0; i < rowCount; ++i) {
            Row& row = _rows[i];
            const bool fromScrollback = i < _scrollOffset;
            const uint32_t index = fromScrollback ? _scrollOffset - 1U - i : i - _scrollOffset;
            const uint64_t revision = fromScrollback ? scrollbackRevision : screen.GetRowRevision(static_cast<uint16_t>(index));
            if (row.valid && row.fromScrollback == fromScrollback && row.index == index && row.revision == revision) {
                continue;
            }
            row.valid = true;
            row.fromScrollback = fromScrollback;
            row.index = index;
            row.revision = revision;
            if (fromScrollback) {
                const Span<const TerminalCell> line = screen.GetScrollbackRow(index);
                Rebuild(row, line.first(std::min<size_t>(line.size(), cols)));
            } else {
                screen.CopyRow(static_cast<uint16_t>(index), _cellBuffer);
                Rebuild(row, _cellBuffer);
            }
            ++_rebuiltRows;
        }

        const TerminalCursor cursor = screen.GetCursor();
        _cursor = {cursor.row, cursor.col, cursor.visible && _scrollOffset == 0, cursor.blink};
    }

    TerminalRowView TerminalView::GetRow(uint16_t row) const {
        if (row >= _rows.size()) {
            return {};
        }
        const Row& source = _rows[row];
        return {Span<const TerminalRun>(source.runs.data(), source.runs.size()), StringView(source.text.data(), source.text.size())};
    }

    void TerminalView::Rebuild(Row& row, Span<const TerminalCell> cells) {
        row.runs.clear();
        row.text.clear();
        bool open = false;
        CellLook openLook;
        for (size_t col = 0; col < cells.size(); ++col) {
            const TerminalCell& cell = cells[col];
            if (cell.width == 0) {
                // The right half of a wide character: the run that holds the left half already counts it
                continue;
            }
            const CellLook look = LookOf(cell);
            if (DrawsNothing(cell, look)) {
                open = false;
                continue;
            }
            const uint16_t width = std::max<uint8_t>(cell.width, 1);
            if (!open || openLook.fg != look.fg || openLook.bg != look.bg || openLook.attributes != look.attributes) {
                row.runs.push_back({.col = static_cast<uint16_t>(col), .fg = look.fg, .bg = look.bg, .attributes = look.attributes, .textOffset = static_cast<uint32_t>(row.text.size())});
                open = true;
                openLook = look;
            }
            TerminalRun& run = row.runs.back();
            run.cellCount = static_cast<uint16_t>(run.cellCount + width);
            Utf8::Append(row.text, IsBlank(cell) ? kBlank : cell.codepoint);
            run.textBytes = static_cast<uint32_t>(row.text.size()) - run.textOffset;
        }
    }

}  // namespace BECore
