#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <expected>

/// The notes of a project: what a person or an agent wrote about it (`.claude/rules/project-notes.md`)
namespace BECore {

    class FileSystem;

    /// At the root of a project folder
    inline constexpr StringView kProjectNotesFile = "PROJECT_NOTES.md";

    inline constexpr size_t kMaxNoteSections = 12;
    inline constexpr size_t kMaxNoteTitleBytes = 60;
    inline constexpr size_t kMaxNoteTextBytes = 2048;
    /// What a write keeps the file within, and what a read answers of a file a person made larger
    inline constexpr size_t kMaxNotesBytes = 8192;
    /// A larger file is neither read nor written
    inline constexpr size_t kMaxNotesReadBytes = 65536;

    inline constexpr StringView kNotesFull = "notes_full";
    inline constexpr StringView kNotesUnreadable = "notes_unreadable";

    /// A `## <title>` section of a notes text; its views and offsets are into that text
    struct ProjectNoteSection {
        StringView title;
        /// Without the blank lines around it
        StringView text;
        size_t begin = 0;    ///< of the heading line
        size_t textEnd = 0;  ///< past the last line that is not blank, the heading line when there is no other
        size_t end = 0;      ///< the next heading of either level, or the end of the text
    };

    struct ParsedProjectNotes {
        /// What no section owns, the `# Project notes` line left out: the lines before the first section and those after a `# ` line
        String preamble;
        Vector<ProjectNoteSection> sections;
    };

    /// @p notes may hold anything; its views live as long as it does
    [[nodiscard]] ParsedProjectNotes ParseProjectNotes(StringView notes);

    struct ProjectNoteChange {
        /// The whole new text; nothing when there is nothing to write
        Optional<String> notes;
        /// The title as the text has it
        String section;
        bool removed = false;
    };

    /**
     * @brief @p notes with the section @p title, matched without ASCII case, holding @p text: replaced whole, appended when there is none, removed
     * for a blank @p text. Every other byte is kept.
     *
     * @return `invalid_params` for a title or a text that cannot be a section, `notes_full` for a result over a bound that @p notes was not
     * already past by as much: a change that does not grow the notes always works
     */
    [[nodiscard]] std::expected<ProjectNoteChange, ControlError> ComposeProjectNote(StringView notes, StringView title, StringView text);

    /// The text of the notes file of @p folder, empty when there is none. `notes_unreadable` for a link, for what is no file and for a file over
    /// kMaxNotesReadBytes: a project from somebody else could point the name at a private file
    [[nodiscard]] std::expected<String, ControlError> ReadProjectNotes(const Path& folder);

    /// Replaces the notes file of @p folder atomically; `notes_unreadable` when the temporary file it writes first is a link, `write_failed` otherwise
    [[nodiscard]] std::expected<void, ControlError> WriteProjectNotes(const Path& folder, StringView notes);

    /// Whether the open project has notes that read and hold something
    [[nodiscard]] bool HasProjectNotes(const FileSystem& files);

    /// Whether a project is open and it has no notes, or a file under its `config/` or `assets/` is newer than the notes file. Lists both
    /// folders, so it is for a save, not for a frame
    [[nodiscard]] bool AreProjectNotesStale(const FileSystem& files);

}  // namespace BECore
