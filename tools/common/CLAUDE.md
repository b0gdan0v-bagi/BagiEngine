# tools/common

Code several tools share: flat modules `bagi_<name>.py`, standard library only, no package. A tool imports one as `tools/control` is imported: `sys.path.insert(0, str(<tools> / "common"))` relative to its own `__file__`, then `import bagi_<name>`. A tool that is copied somewhere without its neighbours cannot import from here (`web/serve.py` in its image, `todo/bagitodo_cli.py`, `alltests/alltests_host.py` in an arena run); what an arena run does copy is `TOOL_NEIGHBOURS` of `arena/arena_run.py`, so a module the runner starts to use is added there.

Tests: `.venv/bin/python -m pytest tools/common/tests`. A Windows failure is shown on any system: an `os.replace` patched to raise `PermissionError`, a function given the system's name and a recording call.

## Process groups and trees (`bagi_process.py`)

A tool starts a child it may have to kill with `group_options` and ends it with `kill_tree`; it never calls `taskkill` or `killpg` on its own.

- `group_options(creationflags)`: a group of its own; Windows has `taskkill`'s walk of the tree instead, so there the caller's flags are all it gets.
- `detached_options()`: a process that outlives its starter and the starter's terminal. A runner with other needs on Windows (priority, the starter's job) spawns by itself, as `arena_host.start_detached` does.
- `kill_tree(process)`: every wait in it is bounded, so a process that survives the kill is left behind and the caller tells by `poll()`. `wait=False` for a caller that waits itself. A tree that could not be killed costs `process` alone, and the reason is returned, not raised. On Windows the children of a process that has already ended are missed.

## Files (`bagi_files.py`)

A tool never writes a file somebody else reads in place, and never calls `os.replace` on its own: Windows refuses it while the target is open (Python's `open`, a virus scanner, an indexer).

- `write_atomic(path, data)` and `open_atomic(path)`: the new content under a temporary name of its own beside the target, then the replace. A reader sees the old file or the new one, whole; two writers never share the temporary file; a failure removes it and leaves the old file.
- An existing file keeps its mode, a new one gets what the umask allows; `mode=` sets it, from before the first byte.
- `replace(source, target)`: for a source somebody else wrote (a program's output, a name a cleanup looks for). The source stays when it fails, so its owner removes it.
- A refusal is retried for a bounded time, then the `PermissionError` is raised. `while_busy(action)` gives a reader of such a file the same retry, as a file being replaced may refuse to open.

Also in `bagi_files.py`: `file_sha256(path)`, and `remove_tree(folder)` for a tree that may hold git's read-only files, which `shutil.rmtree` cannot delete on Windows.

## Ports and PNG (`bagi_net.py`, `bagi_png.py`)

`free_port()` and `chunk(kind, data)`. The scripts that generate committed content keep their own PNG writers: their output stays byte for byte.

## Git (`bagi_git.py`)

`git(repo, ...)` is the plain "its output, or a `GitError`" and `common_dir(repo)` finds what the worktrees of a repository share. A tool that needs bytes, its own environment or the exit code keeps a call of its own.

## Deploys (`bagi_deploy.py`)

What the deploys of a page (`tools/web`) and of the room server (`tools/rooms`) must not differ in. `empty_stage` is the rule of which folder a deploy may delete: change it only there. Each script keeps its own steps and runner.

## Settings (`bagi_env.py`)

A tool reads a value of a `.env` with `env_value` or `setting`, never with a parser of its own: two parsers give one line two values. An error names the file and the line, never a value. `todo/bagitodo_cli.py` keeps its own reader, as it cannot import from here.
