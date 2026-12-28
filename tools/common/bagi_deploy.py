"""What the deploy scripts of `tools/web` and `tools/rooms` share (`tools/common/CLAUDE.md`, "Deploys"). Standard library only."""

from __future__ import annotations

import os
import shlex
import shutil
import subprocess
from pathlib import Path
from typing import Callable


class DeployError(Exception):
    """A precondition is missing; the message says what to do."""


def format_command(command: list[str]) -> str:
    """The command as a shell of this OS would take it (only for printing)."""
    return subprocess.list2cmdline(command) if os.name == "nt" else shlex.join(command)


def require_railway(which: Callable[[str], str | None]) -> None:
    """For a deploy that goes through `railway`."""
    if not which("railway"):
        raise DeployError("--deploy needs the Railway CLI (`railway`) on PATH: https://docs.railway.com/guides/cli")


def empty_stage(stage_dir: Path, source_dir: Path) -> None:
    """Starts the staging from an empty folder, so a file of an earlier run does not travel with this one.

    Only a folder inside <source>/build is emptied; any other folder must be absent or empty already, so a wrong --stage-dir
    (the source root, a parent of it, the home folder) never loses a file."""
    stage_dir, build_dir = stage_dir.resolve(), (source_dir / "build").resolve()
    if stage_dir.is_relative_to(build_dir) and stage_dir != build_dir:
        if stage_dir.exists():
            shutil.rmtree(stage_dir)
    elif stage_dir.exists() and (not stage_dir.is_dir() or any(stage_dir.iterdir())):
        raise DeployError(f"will not empty {stage_dir}: it is not a folder inside {build_dir} (use an empty or new folder for --stage-dir)")
    stage_dir.mkdir(parents=True, exist_ok=True)
