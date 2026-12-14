# Windows: no console window from the tools the engine runs

- Version: 0.49.8
- Entry: windows-build-console-flash
- Date: 2026-12-13
- Bump: patch

## Changed
- `RunTool` (`BECore/Utils/ToolProcess.h`) starts a program on Windows through `CreateProcessW` with `CREATE_NO_WINDOW` instead of SDL's process API, which cannot ask for it: a console tool (`slangc`, `spirv-cross`) started from a `WIN32` executable, which has no console to share, opened a terminal window for every run. The output, exit code, time limit and output limit behave as before; the arguments are quoted as `CommandLineToArgvW` reads them (`ToolProcessTest.ArgumentsReachTheToolAsTheyAre`).
- The helper of `tools/runlog` starts with `CREATE_NO_WINDOW` instead of `DETACHED_PROCESS`: the venv's `python.exe` is a launcher, and its interpreter got a visible window.
