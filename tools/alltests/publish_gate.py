"""What the command of a build target of BagiTodo's page Builds asks of the full test run before and after a build: publishing only a
commit that is green and no branch under review, and the run of a built commit started ahead of its Publish. The APK
(`tools/mobile/apk_target.py`) and the web targets share it, so what may be published is one rule. Standard library only.
"""

from __future__ import annotations

import os
import subprocess
import sys
from pathlib import Path
from typing import Callable, Mapping

sys.path.insert(0, str(Path(__file__).resolve().parent))

import alltests  # noqa: E402
import alltests_results  # noqa: E402

PRIVATE_BRANCH_PREFIX = "todo/"
# The variables BagiTodo sets for the command of a Publish: the ready file and the commit it was built at
PUBLISH_FILE_VARIABLE = "TODO_PUBLISH_FILE"
BUILD_SHA_VARIABLE = "TODO_BUILD_SHA"
ALLTESTS_SCRIPT = Path(__file__).resolve().parent / "alltests.py"
# alltests.py: 0 green, 3 red (both record a result), 1 an error (nothing is recorded)
ALLTESTS_RECORDED = (0, 3)
BACKGROUND_LOG = "background.log"


class PublishError(Exception):
    """A target cannot be built or published; the message names what and never a secret."""


def owner_checkout(root: Path) -> Path:
    """The main worktree of the repository of `root`, where its `.env` lives: the folder that holds the common `.git`."""
    common = Path(alltests_results.git(root, "rev-parse", "--path-format=absolute", "--git-common-dir"))
    if common.name != ".git":
        raise PublishError(f"{root}: the repository keeps its git data in {common}, so its checkout and .env are unknown; pass --env-dir")
    return common.parent


def current_branch(root: Path, environ: Mapping[str, str] = os.environ) -> str:
    """The branch BagiTodo built (`TODO_BUILD_BRANCH`; its worktree is detached), else the checked-out one."""
    return environ.get("TODO_BUILD_BRANCH") or alltests_results.git(root, "rev-parse", "--abbrev-ref", "HEAD")


def recorded_result(root: Path, commit: str) -> dict | None:
    """The alltests record of `commit` (None: there is none, or the results file cannot be read)."""
    try:
        return alltests_results.load(alltests_results.default_results_file(root)).get("results", {}).get(commit)
    except (alltests_results.GitError, OSError, ValueError):
        return None


def report_recorded(root: Path, commit: str, record: dict) -> str:
    """Tell the store the recorded result of `commit`, so BagiTodo's page Builds shows it beside a build of a commit tested before (a
    run reports its own); the line for the log. A store that does not take it costs the badge only."""
    state = alltests.TESTS_GREEN if record.get("status") == alltests_results.GREEN else alltests.TESTS_RED
    why = alltests.report_tests(owner_checkout(root), [sys.executable, str(alltests.TODO_SCRIPT)], commit, state, alltests.tests_detail(record)).why
    return f"alltests: tests {state} of {commit[:12]} reported to the store" if not why else f"alltests: the result of {commit[:12]} was not reported to the store: {why}"


def alltests_command(root: Path, commit: str, area: str) -> list[str]:
    """The full test run of `commit`, with --wait: a run that holds the work folder (the build's in the background, a hand run) is
    waited for and its result taken. The repository is the main checkout, whose `.env` the run's todo CLI reads and which outlives
    BagiTodo's worktree."""
    repo = owner_checkout(root)
    return [sys.executable, str(ALLTESTS_SCRIPT), "--repo", str(repo), "--commit", commit, "--area", area, "--wait"]


def start_alltests(root: Path, commit: str, area: str, runner: Callable[..., subprocess.CompletedProcess] = subprocess.run) -> str:
    """Run the full test run of `commit` (it records the result the gate reads); "" when it recorded one, else why not."""
    command = alltests_command(root, commit, area)
    print(f"alltests gate: commit {commit[:12]} has no alltests result: running the full test run (or waiting for the one that runs)", flush=True)
    print("$ " + " ".join(command), flush=True)
    try:
        code = runner(command, cwd=root, check=False).returncode
    except OSError as error:
        return f"cannot start {command[0]}: {error}"
    return "" if code in ALLTESTS_RECORDED else f"alltests.py failed with exit code {code} and recorded nothing (the lines above)"


def start_background_tests(root: Path, area: str, environ: Mapping[str, str] = os.environ,
                           recorded: Callable[[Path, str], dict | None] = recorded_result, running=alltests.running_commit,
                           spawn: Callable[..., subprocess.Popen] = subprocess.Popen) -> str:
    """After a build: start the full test run of HEAD as a process of its own that the caller does not wait for, unless the commit
    has a result, its run is going already, or the branch is never published. The line that says which."""
    branch = current_branch(root, environ)
    head = alltests_results.git(root, "rev-parse", "HEAD")
    if branch.startswith(PRIVATE_BRANCH_PREFIX):
        return f"alltests: not started for {branch}, which is never published"
    record = recorded(root, head)
    if record is not None:
        return f"alltests: commit {head[:12]} has a result already\n{report_recorded(root, head, record)}"
    work = alltests_results.default_work_dir(root)
    if running(work) == head:
        return f"alltests: the run of commit {head[:12]} is going already"
    log = work / BACKGROUND_LOG
    log.parent.mkdir(parents=True, exist_ok=True)
    command = alltests_command(root, head, area)
    try:
        with log.open("w", encoding="utf-8") as stream:
            # A session of its own, so it outlives this command and BagiTodo, which ends when the build is handed over
            process = spawn(command, cwd=command[command.index("--repo") + 1], stdin=subprocess.DEVNULL, stdout=stream,
                            stderr=subprocess.STDOUT, start_new_session=True)
    except OSError as error:
        return f"alltests: could not start the full test run ({error}); Publish runs it"
    return f"alltests: started the full test run of {head[:12]} in the background (pid {process.pid}, log {log})"


def branch_refusal(branch: str) -> str:
    """Why `branch` is never published, or "": a command asks it by itself when it has costlier checks before the gate."""
    if branch.startswith(PRIVATE_BRANCH_PREFIX):
        return f"{branch} is the branch of an entry under review: publish from the base branch, or build the private target"
    return ""


def check_publish(root: Path, environ: Mapping[str, str] = os.environ, gate=alltests_results.check,
                  tests: Callable[[str], str] | None = None, recorded: Callable[[Path, str], dict | None] = recorded_result) -> str:
    """Why publishing is refused, or "" when it may go on: never a `todo/` branch, and only a commit with a green full test run.
    With `tests`, a commit that has no result at all gets it from `tests(commit)` (which says why it could not, or ""); a red
    result is never run again here, since the same commit would fail the same way."""
    refused = branch_refusal(current_branch(root, environ))
    if refused:
        return refused
    ignored = [root / "build", *(root / folder for folder in alltests.VENV_FOLDERS)]
    verdict = gate(root, ignored=ignored)
    if verdict.green or tests is None or not verdict.commit or recorded(root, verdict.commit) is not None:
        return "" if verdict.green else verdict.message
    # The run tests the commit, the gate also wants the tree to be that commit: a dirty tree would be refused after an hour
    changed = alltests_results.uncommitted(root, ignored)
    if changed:
        return f"{root} has uncommitted changes ({'; '.join(changed[:alltests_results.CHANGES_SHOWN])}), so no test run is started"
    failed = tests(verdict.commit)
    if failed:
        return failed
    verdict = gate(root, ignored=ignored)
    return "" if verdict.green else verdict.message


def require_publishable(root: Path, area: str, environ: Mapping[str, str] = os.environ, gate=alltests_results.check,
                        tests: Callable[[Path, str, str], str] = start_alltests,
                        recorded: Callable[[Path, str], dict | None] = recorded_result) -> None:
    """The gate of a publish of a ready file: `root` is at the commit the file was built at (`TODO_BUILD_SHA`, when set) and that
    commit may be published, after the full test run of a commit that has no result. A refusal is a PublishError
    `not published: ...`."""
    head = alltests_results.git(root, "rev-parse", "HEAD")
    expected = environ.get(BUILD_SHA_VARIABLE)
    if expected and expected != head:
        raise PublishError(f"not published: {root} is at {head[:12]}, the build was made at {expected[:12]}")
    record = recorded(root, head)
    if record is not None:
        # A missing result is reported by the run the gate starts or waits for
        print(report_recorded(root, head, record), flush=True)
    refused = check_publish(root, environ, gate, tests=lambda commit: tests(root, commit, area), recorded=recorded)
    if refused:
        raise PublishError(f"not published: {refused}")
