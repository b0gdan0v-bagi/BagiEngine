"""How the engine's Python tools ask git a plain question (`tools/common/CLAUDE.md`). Standard library only."""

from __future__ import annotations

import subprocess
from pathlib import Path


class GitError(Exception):
    """A git command failed; the message is git's."""


def git(repo: Path, *args: str, strip: bool = True) -> str:
    """What `git -C <repo> <args>` prints. `strip=False` for an output whose leading or trailing blanks mean something."""
    completed = subprocess.run(["git", "-C", str(repo), *args], capture_output=True, text=True, encoding="utf-8", errors="replace", check=False)
    if completed.returncode != 0:
        raise GitError(completed.stderr.strip() or f"git {' '.join(args)} failed with exit code {completed.returncode}")
    return completed.stdout.strip() if strip else completed.stdout


def common_dir(repo: Path) -> Path:
    """The repository that `repo` and every other worktree of it share, as an absolute path."""
    return Path(git(repo, "rev-parse", "--path-format=absolute", "--git-common-dir"))
