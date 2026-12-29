# Restore points keep what the editor used to miss

- Version: 1.92.1
- Entry: restore-points
- Date: 2026-12-28
- Bump: patch

## Added
- `project_history` answers `problem` (the last point could not be made, or lacks entries) and `leftOut` (the entries that could not be read; for one point too). The Project files tab of History shows the same line, and a notice says when it starts.
- `ListProjectFiles` takes an optional list for the entries it cannot read; without it such an entry is still an error. `FileSystem::NoteProjectWrite()` and `GetProjectWriteCount()`.

## Changed
- One file that cannot be read, such as one another program holds, no longer stops every restore point: it is left out and named. A restore never removes or writes over such an entry; it is in `left`.
- Every write of the editor into the project gets a restore point: materials, node files, screens, terrain maps, imports, generated art and model detail levels too.
- Delete and Rename in Files keep a restore point of the file first. When none can be made the dialog says why and asks once more.
- A project with many restore points no longer reads all of them for each new one.
- A point with left-out entries is written in a form that an older editor refuses to restore.
