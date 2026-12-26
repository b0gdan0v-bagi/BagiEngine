#pragma once

#include <BECore/Types/Types.h>
#include <Widgets/EditorLayout/EditorCommands.h>

namespace BECore {

    /// Whether a word of @p text starts at @p index, which is inside it: the first character, the one after a separator, or an upper case letter after a lower case
    /// one ("commandPalette" has two words). Only an ASCII letter or digit is part of a word
    [[nodiscard]] bool IsWordStart(StringView text, size_t index);

    /**
     * @brief The commands the palette lists for @p query, best match first.
     *
     * A command matches when the characters of the query (spaces ignored, case ignored) appear in its title or in its id
     * in that order. The score rewards a match at the start of the title, at the start of a word and in a run, so "lay"
     * puts "Reset Layout" before a title that only has an l, an a and a y far apart. A match in the title beats one in the id.
     * Commands with the same score keep the order of @p commands. An empty query (or spaces only) lists all of them in
     * their order. A command the editor's host does not offer (`EditorHost.h`) is never listed.
     *
     * No ImGui context.
     */
    [[nodiscard]] Vector<const EditorCommand*> FilterCommands(StringView query, Span<const EditorCommand> commands);

    /// FilterCommands into @p out: clears it and keeps its capacity, so a caller that keeps the vector allocates only while it grows.
    /// Scores in the thread's ScratchArena; allocates nothing from the heap once the arena has its chunk.
    void FilterCommandsInto(StringView query, Span<const EditorCommand> commands, Vector<const EditorCommand*>& out);

    /// The row selected after moving @p delta rows from @p selected in a list of @p count rows: wraps at both ends, 0 for an
    /// empty list. A @p selected outside the list is brought into it first.
    [[nodiscard]] int MoveSelection(int selected, int delta, int count);

}  // namespace BECore
