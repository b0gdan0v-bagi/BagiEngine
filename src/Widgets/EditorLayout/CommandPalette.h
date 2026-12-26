#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <Widgets/EditorLayout/Find/FindField.h>
#include <Widgets/EditorLayout/Find/FindModel.h>
#include <Widgets/Feedback/UIMotion.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /// Longest query the list's field takes
    inline constexpr size_t kMaxPaletteQueryLength = 64;

    /**
     * @brief The list of the editor's search: a popup with a text field and the rows of `FindModel` that match it.
     *
     * Owned by EditorLayoutWidget, which calls Open() on view.commandPalette and Draw() once per frame inside its window.
     * It fades in as it opens. Up and Down move the selection, Enter or a click chooses, Esc or a click outside closes. Nothing is selected while the first row
     * ends the session, so a plain Enter never does that. Draw returns the chosen row after the popup is closed; the caller goes there (`JumpToFound`), so a
     * command that opens a popup of its own does not do it from inside this one.
     */
    class CommandPalette {
    public:
        void Open() {
            _openRequested = true;
        }

        /**
         * Draws the popup over @p field, or in the upper middle of the screen without one. @p gather is asked for what to search when the list opens, and
         * again when @p version, which has to move whenever the commands are another list, moved while it is open. Returns what was chosen.
         */
        [[nodiscard]] Optional<FindKey> Draw(FunctionRef<FindSources()> gather, uint64_t version, const Optional<FindFieldRect>& field);

        /// For a test, which gives it the files and the watcher it reads
        [[nodiscard]] FindModel& GetModel() {
            return _model;
        }

    private:
        /// Makes the rows of the query and keeps the selection on them
        void UpdateRows();
        /// Draws the rows and, after the last one of a capped kind, how many are left out; returns the row that was clicked, or -1
        [[nodiscard]] int DrawRows(bool scrollToSelected) const;

        FindModel _model;
        char _query[kMaxPaletteQueryLength + 1] = {};
        int _selected = -1;  // -1: none
        /// The row the person moved to, kept over rows that are made again; none while the selection is the default one
        Optional<FindKey> _picked;
        bool _openRequested = false;
        bool _focusQuery = false;
        Fade _fade;
        uint64_t _commandsVersion = 0;
    };

}  // namespace BECore
