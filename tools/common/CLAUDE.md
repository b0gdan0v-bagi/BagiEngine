# tools/common

Code several tools share: flat modules `bagi_<name>.py`, standard library only, no package. A tool imports one as `tools/control` is imported: `sys.path.insert(0, str(<tools> / "common"))` relative to its own `__file__`, then `import bagi_<name>`. A tool that is copied somewhere without its neighbours cannot import from here (`web/serve.py` in its image, `todo/bagitodo_cli.py`, `alltests/alltests_host.py` in an arena run); what an arena run does copy is `TOOL_NEIGHBOURS` of `arena/arena_run.py`, so a module the runner starts to use is added there.

Tests: `.venv/bin/python -m pytest tools/common/tests`. A Windows failure is shown on any system, by an `os.replace` patched to raise `PermissionError`.

## Replacing a file (`bagi_files.py`)

A tool never writes a file somebody else reads in place, and never calls `os.replace` on its own: Windows refuses it while the target is open (Python's `open`, a virus scanner, an indexer).

- `write_atomic(path, data)` and `open_atomic(path)`: the new content under a temporary name of its own beside the target, then the replace. A reader sees the old file or the new one, whole; two writers never share the temporary file; a failure removes it and leaves the old file.
- An existing file keeps its mode, a new one gets what the umask allows; `mode=` sets it, from before the first byte.
- `replace(source, target)`: for a source somebody else wrote (a program's output, a name a cleanup looks for). The source stays when it fails, so its owner removes it.
- A refusal is retried for a bounded time, then the `PermissionError` is raised. `while_busy(action)` gives a reader of such a file the same retry, as a file being replaced may refuse to open.
