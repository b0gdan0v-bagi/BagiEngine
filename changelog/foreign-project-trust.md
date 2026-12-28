# A project from somebody else cannot run code or choose settings of the program

- Version: 1.90.0
- Entry: foreign-project-trust
- Date: 2026-12-28
- Bump: minor

## Added
- `FileSystem::ResolveContentPath()` for paths that come from content data, `FileSystem::GetProgramRoots()`, `FindProgramScript()`, `ResolveStartProgram()`, `PathIsNetwork()`, `IsProjectConfig()` and `OpenProgramConfig()`.

## Changed
- The editor takes its Python tools, the ArtGen workflows and the todo workers only from the program's own folders. A script in the `tools/` of an open project is not run, and the log says so. `FindEngineScript` is deprecated: use `FindProgramScript`.
- While a project is open, `control`, `controlPort`, `manualClock` and `headless` of its `ApplicationConfig.xml` are not taken (the command line still sets them), and its `ReleaseConfig.xml` is not read.
- While a project is open, a `FileSink` writes only a plain `*.log` name that is no link: a path is refused, another name gets `.log` appended.
- Windows: `ResolvePath` refuses a network or device path outside the content roots and the project, before the disk is asked. A project on a share keeps its own paths.
- Windows: a program started by a bare name is never taken from the current folder, and an agent's chat starts its programs the same way.
- The Insert buttons of a chat put a space for a line break or a control character, so a text from a project cannot press Enter.
- A set's manifest that names an absolute path outside the app is refused.
