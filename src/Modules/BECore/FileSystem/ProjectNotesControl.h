#pragma once

namespace BECore {

    class ControlService;
    class FileSystem;

    /**
     * @brief Registers the methods of the project notes (ProjectNotes.h) on the project that @p files has open, in both run modes
     *
     * - `project_notes` answers `{about, path, bytes, maxBytes, preamble?, sections: [{title, text}], truncated?}`. Of a file that a person made
     *   larger than kMaxNotesBytes the sections past the bound are left out and the last one taken is cut, with `truncated`.
     * - `project_note_write {section, text}` answers `{path, section, sections: [title], bytes, maxBytes, removed?}` (ComposeProjectNote).
     * - Both fail with `no_project` without an open project and `notes_unreadable` (ReadProjectNotes).
     *
     * @p files must outlive the registration.
     */
    void RegisterProjectNotesControl(ControlService& service, const FileSystem& files);

}  // namespace BECore
