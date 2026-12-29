# One copy of the code that starts programs and asks over HTTP

- Version: 1.92.10
- Entry: process-http-copies
- Date: 2026-12-29
- Bump: patch

## Added
- `BECore/Utils/RequestWorker.h`: `RequestWorker<TRequest, TReply>` asks one blocking request at a time on a thread of its own.
- `BECore/Utils/ProcessAnswer.h`: `ProcessAnswer` collects the whole output of a `ChildProcess`, with a bound on its size and an optional time limit.
- `OpenWithSystem()` in `BECore/Utils/ToolProcess.h` opens a page, a file or a folder with the program of the system.
- `ChildEnvironment()` in `BECore/Utils/ChildProcess.h` gives the environment of this process with variables removed, set or a folder added to `PATH`.

## Changed
- Windows: `ChildProcess` refuses a batch file whose name ends in a dot or a space (`tool.cmd.`), as it refuses `tool.cmd`. Such a name used to run through `cmd.exe`.
- The release check stops `curl` when its answer is too long, and a second check on the same object starts clean.
- Linux: `ChildProcess` closes inheritable descriptors up to 4096 in the program it starts, 1024 before.
