#pragma once

#include <BECore/Types/Types.h>
#include <Widgets/Terminal/TerminalView.h>

namespace BECore::Tests {

    /// What @p view shows: a line per row, every run at its column
    inline String ViewText(const TerminalView& view) {
        String text;
        for (uint16_t row = 0; row < view.GetRowCount(); ++row) {
            const TerminalRowView line = view.GetRow(row);
            uint16_t col = 0;
            for (const TerminalRun& run : line.runs) {
                text.append(run.col > col ? run.col - col : 0, ' ');
                text.append(line.text.data() + run.textOffset, run.textBytes);
                col = static_cast<uint16_t>(run.col + run.cellCount);
            }
            text.push_back('\n');
        }
        return text;
    }

    /// The runs of every row with a space after each: the gaps between words are one space, whatever columns the program padded them to
    inline String RunsText(const TerminalView& view) {
        String text;
        for (uint16_t row = 0; row < view.GetRowCount(); ++row) {
            const TerminalRowView line = view.GetRow(row);
            for (const TerminalRun& run : line.runs) {
                text.append(line.text.data() + run.textOffset, run.textBytes);
                text.push_back(' ');
            }
        }
        return text;
    }

}  // namespace BECore::Tests
