# Windows: RunTool refuses a batch file

- Version: 1.105.1
- Entry: run-tool-batch-files
- Date: 2026-12-29
- Bump: patch

## Changed
- On Windows `RunTool` refuses a `.bat` or `.cmd` program with the error of `ChildProcess`, before anything starts: `cmd.exe` could read an argument of it as a command. `BAGI_ADB` set to a batch wrapper is refused too: point it at `adb.exe`.
