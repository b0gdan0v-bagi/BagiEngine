"""
Where a machine keeps the models of its CI runs (tools/artgen/ci/CLAUDE.md, "Model runs"): `<BAGI_CI_HOME or ~/.bagi-ci>/artgen`,
with a folder `<game>/<run>` per run. The CI runner prunes nothing of it and no script empties a folder of it: an Accept may come
for a run long after its job. Standard library only, and it imports none of the pipeline: whoever reads or writes the store imports
this.
"""

import os
import re
import subprocess
import time
from pathlib import Path, PurePosixPath

# The runner's own two variables: where its home is, and the number of the run a job belongs to
HOME_ENV = "BAGI_CI_HOME"
RUN_ENV = "CI_RUN_ID"
# A folder of the root that is no game's: what a person puts there is read by a run, never written
INBOX = "inbox"
UNSAFE = re.compile(r"[^A-Za-z0-9._-]")


def root(environ=None):
    """The store of this machine."""
    environ = os.environ if environ is None else environ
    return Path(environ.get(HOME_ENV) or Path.home() / ".bagi-ci") / "artgen"


def _safe(text):
    """`text` as one folder name, "" when nothing of it can be one."""
    name = UNSAFE.sub("_", text)
    return name if name.strip(".") else ""


def _common_dir(folder):
    command = ["git", "-C", str(folder), "rev-parse", "--path-format=absolute", "--git-common-dir"]
    try:
        done = subprocess.run(command, capture_output=True, encoding="utf-8", errors="replace", check=False)
    except OSError:
        return None
    return Path(done.stdout.strip()) if done.returncode == 0 and done.stdout.strip() else None


def game_name(game_root):
    """The name of the game's folder in the store. A job runs in a worktree whose own name is a number, so a git checkout is named
    after its main checkout."""
    folder = Path(game_root).resolve()
    common = _common_dir(folder)
    if common is not None and common.name == ".git":
        folder = common.parent
    name = _safe(folder.name) or "game"
    return f"{name}_" if name.lower() == INBOX else name


def new_run_folder(game_root, environ=None):
    """Makes and returns the folder of this run, which holds nothing. Two runs can carry one number (the server and a local run
    count apart), so a folder that holds anything is left as it is and the next free `<run>-2`, `-3` is taken."""
    environ = os.environ if environ is None else environ
    run = _safe(environ.get(RUN_ENV) or "") or f"local-{time.strftime('%Y%m%d-%H%M%S')}"
    parent = root(environ) / game_name(game_root)
    parent.mkdir(parents=True, exist_ok=True)
    number = 1
    while True:
        folder = parent / (run if number == 1 else f"{run}-{number}")
        try:
            folder.mkdir()
            return folder
        except FileExistsError:
            if folder.is_dir() and not any(folder.iterdir()):
                return folder
            number += 1


def path_in_store(file, run_folder):
    """The `/`-separated path under the root of a file of a run folder: what stays true when the home of the machine moves."""
    return PurePosixPath(run_folder.parent.name, run_folder.name, *file.relative_to(run_folder).parts).as_posix()
