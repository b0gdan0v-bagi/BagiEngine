"""
The recorder of tools/runlog: what a run of a build or of ctest knows about where and when it ran, the run record, and
the send that never waits (tools/runlog/CLAUDE.md).

The store is reached only through the public CLI `todo.py runs put --file <file>`: a detached helper process (this file with
`--helper`) runs it and deletes the file, so a slow or absent service costs the caller nothing. Nothing here raises.
Standard library only.
"""

from __future__ import annotations

import json
import os
import re
import secrets
import socket
import subprocess
import sys
import tempfile
from datetime import datetime, timezone
from pathlib import Path

MAX_COMMAND = 1000
MAX_ITEM_NAME = 500
MAX_ITEMS = 50000
# The helper outlives its parent, so a service that never answers must not leave a process behind for good.
HELPER_TIMEOUT_S = 300
TODO_PY = Path(__file__).resolve().parent.parent / "todo" / "todo.py"
DEFAULT_LOGIN_FILE = "~/.config/bagitodo/login.json"
RUNS_OFF = {"0", "false", "no", "off"}
WORKERS_SUFFIX = ".workers"
WORKER_NAME = re.compile(r"^w\d+$")
LOOP_BRANCH = re.compile(r"^todo/(?:[^/]+/)*([^/]+)$")
ENV_LINE = re.compile(r"^\s*(?:export\s+)?TODO_API_URL\s*=\s*\S")
GIT_TIMEOUT_S = 20


def _git(cwd, *args):
    """Output of a git command in `cwd`, or None when git or the repository is missing."""
    try:
        done = subprocess.run(
            ["git", *args],
            cwd=str(cwd),
            stdin=subprocess.DEVNULL,
            stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=GIT_TIMEOUT_S,
        )
    except (OSError, subprocess.SubprocessError):
        return None
    return done.stdout.strip() if done.returncode == 0 else None


def repository_and_worker(top):
    """`<x>.workers/w<k>` is the worker `w<k>` of the repository `<x>`; any other folder is its own repository."""
    top = Path(top)
    if top.parent.name.endswith(WORKERS_SUFFIX) and WORKER_NAME.match(top.name):
        return top.parent.name[: -len(WORKERS_SUFFIX)], top.name
    return top.name, ""


def entry_of_branch(branch):
    match = LOOP_BRANCH.match(branch or "")
    return match.group(1) if match else ""


def context(cwd, environ=None):
    """Where the run happened: repository, commit, dirty, branch, machine, worker, entry and, when set, area."""
    environ = os.environ if environ is None else environ
    cwd = Path(cwd)
    top = _git(cwd, "rev-parse", "--show-toplevel")
    repository, worker = repository_and_worker(top if top else cwd.resolve())
    branch = _git(cwd, "rev-parse", "--abbrev-ref", "HEAD") if top else None
    status = _git(cwd, "status", "--porcelain") if top else None
    result = {
        "repository": repository,
        "commit": (_git(cwd, "rev-parse", "HEAD") or "") if top else "",
        "dirty": bool(status),
        "branch": "" if branch in (None, "HEAD") else branch,
        "machine": socket.gethostname().split(".")[0],
        "worker": worker,
        "entry": environ.get("TODO_ENTRY") or entry_of_branch(branch),
    }
    if environ.get("TODO_RUNS_AREA"):
        result["area"] = environ["TODO_RUNS_AREA"]
    return result


def enabled(environ=None):
    """`TODO_RUNS=0` records nothing; a run inside pytest records nothing unless `TODO_RUNS=1`."""
    environ = os.environ if environ is None else environ
    flag = environ.get("TODO_RUNS", "").strip().lower()
    if flag in RUNS_OFF:
        return False
    if "PYTEST_CURRENT_TEST" in environ and flag != "1":
        return False
    return True


def _env_file_has_url(folder):
    path = folder / ".env"
    try:
        for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
            if ENV_LINE.match(line):
                return True
    except OSError:
        pass
    return False


def _default_login_file(environ):
    """Where `todo.py login` writes without `TODO_LOGIN_FILE` (bagitodo_cli.login_file): under `XDG_CONFIG_HOME` when set."""
    config = environ.get("XDG_CONFIG_HOME")
    return os.path.join(config, "bagitodo", "login.json") if config else DEFAULT_LOGIN_FILE


def store_configured(cwd, environ=None):
    """The loader's own order: the environment, a `.env` from the folder upwards, the sign-in file. None: no queue grows."""
    environ = os.environ if environ is None else environ
    if environ.get("TODO_API_URL"):
        return True
    folder = Path(cwd).resolve()
    for candidate in (folder, *folder.parents):
        if _env_file_has_url(candidate):
            return True
    login = Path(os.path.expanduser(environ.get("TODO_LOGIN_FILE") or _default_login_file(environ)))
    try:
        return login.is_file() and login.stat().st_size > 0
    except OSError:
        return False


def _cut(text, limit):
    return text if len(text) <= limit else text[:limit]


def make_run(kind, command, started, seconds, result, counts, items, context):
    """The run record. `started` is epoch seconds; `items` are {name, durationMs, result}, the slowest kept when over the limit."""
    when = datetime.fromtimestamp(started, tz=timezone.utc)
    kept = []
    for item in items:
        kept.append(
            {
                "name": _cut(str(item["name"]), MAX_ITEM_NAME),
                "durationMs": int(item.get("durationMs", 0)),
                "result": item["result"],
            }
        )
    if len(kept) > MAX_ITEMS:
        slowest = sorted(range(len(kept)), key=lambda i: kept[i]["durationMs"], reverse=True)[:MAX_ITEMS]
        kept = [kept[i] for i in sorted(slowest)]
    run = {
        "uid": f"runlog-{when.strftime('%Y%m%dT%H%M%SZ')}-{secrets.token_hex(6)}",
        "kind": kind,
        "command": _cut(command, MAX_COMMAND),
        "startedAt": datetime.fromtimestamp(started).astimezone().isoformat(timespec="seconds"),
        "durationMs": int(round(seconds * 1000)),
        "result": result,
        "passed": int(counts.get("passed", 0)),
        "failed": int(counts.get("failed", 0)),
        "skipped": int(counts.get("skipped", 0)),
        "items": kept,
    }
    for key, value in context.items():
        if key == "dirty" or value not in ("", None):
            run[key] = value
    return run


def _detach_options():
    if os.name == "nt":
        # A console of its own with no window, not DETACHED_PROCESS (no console at all): the venv's python.exe is a launcher that starts the
        # real interpreter as its child, and a console program started with no console to inherit gets a new, visible window
        flags = getattr(subprocess, "CREATE_NO_WINDOW", 0) | getattr(subprocess, "CREATE_NEW_PROCESS_GROUP", 0)
        return {"creationflags": flags}
    return {"start_new_session": True}


def send(run, cwd, spawn=None, environ=None):
    """Hand the run to the detached helper and return at once; the result is one short word for the caller's line."""
    environ = os.environ if environ is None else environ
    spawn = spawn or subprocess.Popen
    if not enabled(environ):
        return "off"
    path = None
    try:
        if not store_configured(cwd, environ):
            return "no store settings"
        handle, path = tempfile.mkstemp(prefix="runlog-", suffix=".json")
        with os.fdopen(handle, "w", encoding="utf-8") as stream:
            json.dump(run, stream)
        spawn(
            [sys.executable, "-I", str(Path(__file__).resolve()), "--helper", str(path)],
            cwd=str(cwd),
            env=dict(environ),
            stdin=subprocess.DEVNULL,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
            close_fds=True,
            **_detach_options(),
        )
        return "queued"
    except Exception as error:  # the recorder never changes the caller's exit code
        if path:
            try:
                os.unlink(path)
            except OSError:
                pass
        return f"not sent ({type(error).__name__}: {error})"


def _helper(path):
    try:
        subprocess.run(
            [sys.executable, str(TODO_PY), "--actor", "runlog", "runs", "put", "--file", path],
            stdin=subprocess.DEVNULL,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
            timeout=HELPER_TIMEOUT_S,
        )
    except (OSError, subprocess.SubprocessError):
        pass
    finally:
        try:
            os.unlink(path)
        except OSError:
            pass


def run_helper(argv):
    if len(argv) == 2 and argv[0] == "--helper":
        _helper(argv[1])
        return 0
    return 2


if __name__ == "__main__":
    sys.exit(run_helper(sys.argv[1:]))
