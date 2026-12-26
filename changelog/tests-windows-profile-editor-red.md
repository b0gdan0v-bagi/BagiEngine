# A tutorial step that names a missing node no longer crashes an optimised build; Windows tests are green in the profile build

- Version: 1.66.2
- Entry: tests-windows-profile-editor-red
- Date: 2026-12-26
- Bump: patch

## Changed
- A tutorial step whose target node is not in the scene crashed an optimised build; such a target now has no rectangle, as in a debug build.
- Windows: `GetFileInfo` makes no heap block for a path of a usual length, so the file watch and the todo signal no longer allocate on a timer.
- `tools/perf/perf.py` on Windows: a benchmark or a `requires` command that runs out of time is ended with its child processes, and the reason of a command that cannot start names the program.
