"""
Where a machine keeps the models of its CI runs (tools/artgen/ci/CLAUDE.md, "Model runs"): `<BAGI_CI_HOME or ~/.bagi-ci>/artgen`,
with a folder `<app>/<run>` per run. The CI runner prunes nothing of it and no script empties a folder of it: an Accept may come
for a run long after its job. Standard library only, and it imports none of the pipeline: whoever reads or writes the store imports
this.
"""

import hashlib
import os
import re
import subprocess
import time
from pathlib import Path, PurePosixPath

# The runner's own two variables: where its home is, and the number of the run a job belongs to
HOME_ENV = "BAGI_CI_HOME"
RUN_ENV = "CI_RUN_ID"
# The read size of a file that is hashed: a model is large
HASH_BLOCK = 1 << 20
# Windows refuses to rename over a file another program has open: a reader of it, a virus scanner, an indexer
REPLACE_ATTEMPTS = 50
REPLACE_WAIT_SECONDS = 0.02
# A folder of the root that is no app's: what a person puts there is read by a run, never written
INBOX = "inbox"
UNSAFE = re.compile(r"[^A-Za-z0-9._-]")
# The name of a folder of the inbox comes from a web page, so it is one plain folder name: no separator, drive or `..` fits, and no
# dot or space at the end, which Windows drops from a path
INBOX_NAME = re.compile(r"[A-Za-z0-9_](?:[A-Za-z0-9 ._()+-]{0,98}[A-Za-z0-9_()+-])?")
# The name a project goes by where it has no checkout of its own: a folder of the store and a word of a log line
APP_NAME = re.compile(r"[A-Za-z0-9][A-Za-z0-9_-]{0,39}")
# What Windows takes for a device whatever the folder and the extension: no file or folder of that name can be made there
DEVICE_NAMES = frozenset(("con", "prn", "aux", "nul", "conin$", "conout$",
                          *(f"{port}{number}" for port in ("com", "lpt") for number in range(10))))


class InboxError(Exception):
    """Why a folder of the inbox is not taken, a sentence for the person."""


def file_sha256(path):
    """The hex sha256 of a file's bytes: what the `modelFile` of a picture records and an Accept checks."""
    digest = hashlib.sha256()
    with open(path, "rb") as file:
        while block := file.read(HASH_BLOCK):
            digest.update(block)
    return digest.hexdigest()


def replace_file(source, target):
    """`os.replace` that waits for whoever holds one of the two files; the last refusal is raised."""
    for attempt in range(1, REPLACE_ATTEMPTS + 1):
        try:
            os.replace(source, target)
            return
        except PermissionError:
            if attempt == REPLACE_ATTEMPTS:
                raise
            time.sleep(REPLACE_WAIT_SECONDS)


def root(environ=None):
    """The store of this machine."""
    environ = os.environ if environ is None else environ
    return Path(environ.get(HOME_ENV) or Path.home() / ".bagi-ci") / "artgen"


def is_device_name(name):
    return name.split(".")[0].rstrip(" ").casefold() in DEVICE_NAMES


def is_app_name(name):
    """True for an APP_NAME that can be a folder of the store on every machine."""
    return bool(APP_NAME.fullmatch(name)) and name.casefold() != INBOX and not is_device_name(name)


def fitted_app_name(name):
    """`name` made into one that `is_app_name` takes, for a project that gives no name of its own."""
    fitted = re.sub(r"[^A-Za-z0-9_-]", "_", name).lstrip("_-")[:40] or "app"
    return fitted if is_app_name(fitted) else f"app-{fitted}"[:40]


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


def app_name(app_root):
    """The name of the app's folder in the store. A job runs in a worktree whose own name is a number, so a git checkout is named
    after its main checkout."""
    folder = Path(app_root).resolve()
    common = _common_dir(folder)
    if common is not None and common.name == ".git":
        folder = common.parent
    name = _safe(folder.name) or "app"
    return f"{name}_" if name.lower() == INBOX else name


def new_run_folder(app_root, environ=None, name=None):
    """Makes and returns the folder of this run, which holds nothing. Two runs can carry one number (the server and a local run
    count apart), so a folder that holds anything is left as it is and the next free `<run>-2`, `-3` is taken. `name` is the app's
    when the checkout is not the app's: the caller holds it to one plain folder name that is not INBOX."""
    environ = os.environ if environ is None else environ
    run = _safe(environ.get(RUN_ENV) or "") or f"local-{time.strftime('%Y%m%d-%H%M%S')}"
    parent = root(environ) / (name or app_name(app_root))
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


def inside(path, folder):
    """Whether `path` leads, past every link and junction, to something under `folder`, itself a real path."""
    return Path(os.path.realpath(path)).is_relative_to(folder)


def inbox_folder(name, environ=None):
    """The real path of the folder `name` of the inbox; an InboxError unless `name` is a plain folder name (INBOX_NAME) of a folder
    that is really in the inbox, not a link that leads elsewhere."""
    if not INBOX_NAME.fullmatch(name):
        raise InboxError(f"{name!r} is no folder name of the inbox: 1 to 100 of A-Z a-z 0-9 space . _ ( ) + -, the first a letter, "
                         "a digit or _, the last no dot or space")
    inbox = root(environ) / INBOX
    folder = inbox / name
    if not folder.is_dir():
        raise InboxError(f"there is no folder '{name}' in {inbox}")
    real = Path(os.path.realpath(folder))
    if real.parent != Path(os.path.realpath(inbox)):
        raise InboxError(f"{folder} leads out of the inbox")
    return real


def path_in_store(file, run_folder):
    """The `/`-separated path under the root of a file of a run folder: what stays true when the home of the machine moves."""
    return PurePosixPath(run_folder.parent.name, run_folder.name, *file.relative_to(run_folder).parts).as_posix()
