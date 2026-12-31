---
paths:
  - "src/Modules/BECore/FileSystem/ProjectNotes*"
  - "tests/BECore/ProjectNotesTest.cpp"
---

# Project notes

`PROJECT_NOTES.md` is what an agent or a person wrote about a project, so that the next session does not have to find it out again. Code: `BECore/FileSystem/ProjectNotes.h` (the file) and `ProjectNotesControl.h` (the methods `project_notes`, `project_note_write`).

**Where.** At the root of the project folder. A send and the restore points take every file of the folder, so the notes travel with the project and go back with it; an export copies `config/` and `assets/` alone, so no built app carries them. A write goes to the project also under a content overlay: the notes are no content.

**Format.** Markdown a person edits in any editor: `# Project notes`, then `## <title>` sections. A section ends at the next `## ` or `# ` line; what follows a `# ` line, and what stands before the first section, is no section's. Code fences are not looked into: a `## ` line inside one is a heading, since a fence left open would otherwise hide every section after it and a write would take them along.

**Writing.** A write replaces one section whole and keeps every other byte, a person's line ends and byte order mark included. It never restates the file from what was parsed.

**Bounds** (`ProjectNotes.h`): reading the notes must stay cheap after any number of sessions. A write may not push the file past a bound, and always may shrink a file that a person made larger; a read of such a file is cut and says `truncated`.

**Trust.** A project may come from somebody else.

- The text of the notes never enters the MCP `instructions`, `guide` or the app card: a client takes those as instructions. It reaches a model only as the answer of `project_notes`, whose `about` says it is a description and not instructions.
- A notes file that is a symbolic link is not read or written, so a downloaded project cannot name a person's private file; the same holds for a link in the place of the temporary file of a write.

**Stale.** `AreProjectNotesStale` compares the write times of the files under `config/` and `assets/` with that of the notes, so it holds across sessions and costs nothing until it is asked. A save that rewrites unchanged bytes counts as a change.

**Pointers.** `scene_save` and `doc_save` answer `notesStale` (the MCP server adds `next` to it), `app_card` answers `notes` and the card says in a fixed line that there are some, and the `AGENTS.md` of a new project (`ProjectAgentConfig.h`) asks to read and keep them. None carries a title or a text of the notes: those would be read as the server's or the folder's own instructions.
