"""What a command that builds and publishes a file (a job of pipeline `demo` of `pipelines.toml`, or a hand run) asks of the test run
before and after a build: publishing only a commit that is green and no branch under review, and the run of a built commit started
ahead of its publish. The APK
(`tools/mobile/apk_target.py`) and the web targets share it, so what may be published is one rule; `require_build_commit` alone
serves only a page the owner alone opens (`web_target.is_preview`). That run is the full one, or
for a caller that names a `suite` the one of that suite, which a green full run satisfies too. Standard library only.
"""

from __future__ import annotations

import functools
import json
import os
import platform
import re
import subprocess
import sys
from pathlib import Path
from typing import Callable, Mapping

sys.path.insert(0, str(Path(__file__).resolve().parent))

import alltests  # noqa: E402
import alltests_host  # noqa: E402
import alltests_results  # noqa: E402

PRIVATE_BRANCH_PREFIX = "todo/"
# The tags `/sync` makes; any other tag, `v1` or `nightly`, is no release
RELEASE_TAG_PATTERN = re.compile(r"v\d+\.\d+\.\d+")
# The variables the `env` of a publish job of pipelines.toml sets (a hand run sets them itself): the ready file and the commit it was built at
PUBLISH_FILE_VARIABLE = "TODO_PUBLISH_FILE"
BUILD_SHA_VARIABLE = "TODO_BUILD_SHA"
ALLTESTS_SCRIPT = Path(__file__).resolve().parent / "alltests.py"
# alltests.py: 0 green, 3 red (both record a result), 1 an error (nothing is recorded)
ALLTESTS_RECORDED = (0, 3)
BACKGROUND_LOG = "background.log"
PRESETS_FILE = "CMakePresets.json"


class PublishError(Exception):
    """A target cannot be built or published; the message names what and never a secret."""


def owner_checkout(root: Path) -> Path:
    """The main worktree of the repository of `root`, where its `.env` lives: the folder that holds the common `.git`."""
    common = Path(alltests_results.git(root, "rev-parse", "--path-format=absolute", "--git-common-dir"))
    if common.name != ".git":
        raise PublishError(f"{root}: the repository keeps its git data in {common}, so its checkout and .env are unknown; pass --env-dir")
    return common.parent


def current_branch(root: Path, environ: Mapping[str, str] = os.environ) -> str:
    """The branch the job builds (`TODO_BUILD_BRANCH`; its worktree is detached), else the checked-out one."""
    return environ.get("TODO_BUILD_BRANCH") or alltests_results.git(root, "rev-parse", "--abbrev-ref", "HEAD")


def release_tag(root: Path, commit: str) -> str:
    """The name of a release tag `v<X.Y.Z>` on `commit`, annotated or not, "" without one. The tags of the local repository only:
    nothing is fetched."""
    names = alltests_results.git(root, "tag", "--points-at", commit, "--list", "v*").splitlines()
    return next((name for name in names if RELEASE_TAG_PATTERN.fullmatch(name)), "")


def declared_suite(root: Path, suite: str) -> str:
    """`suite` when the repository at `root` declares a visible test preset for it, `<default preset of this OS>-<suite>`, in
    CMakePresets.json or a file that one includes; else "", which leaves a gate asking for the full run. CMakeUserPresets.json is
    not read: the worktree of a test run has none."""
    preset = alltests.DEFAULT_PRESETS.get(platform.system())
    if not preset:
        return ""
    name = alltests.ctest_preset(preset, suite)
    pending, seen = [root / PRESETS_FILE], set()
    while pending:
        file = pending.pop().resolve()
        if file in seen:
            continue
        seen.add(file)
        try:
            presets = json.loads(file.read_text(encoding="utf-8"))
            if any(entry.get("name") == name and not entry.get("hidden") for entry in presets.get("testPresets", [])):
                return suite
            pending += [file.parent / included for included in presets.get("include", [])]
        except (OSError, ValueError, AttributeError, TypeError):
            continue
    return ""


def with_suite(call: Callable, suite: str) -> Callable:
    """`call` told the suite; as it is for the full run, so a caller's injected `gate`, `tests` or `recorded` need take no suite."""
    return functools.partial(call, suite=suite) if suite else call


def recorded_result(root: Path, commit: str, suite: str = "") -> dict | None:
    """The alltests record that answers for `commit` and `suite` (None: there is none, or the results file cannot be read)."""
    try:
        return alltests_results.answering(alltests_results.load(alltests_results.default_results_file(root)), commit, suite)
    except (alltests_results.GitError, OSError, ValueError):
        return None


def alltests_command(root: Path, commit: str, area: str, suite: str = "") -> list[str]:
    """The test run of `commit` (the full one, or that of `suite`), with --wait: a run that holds the work folder (the build's in
    the background, a hand run) is waited for and its result taken. The repository is the main checkout, whose `.env` the run's
    todo CLI reads and which outlives the job's worktree. The script itself may lie in that worktree, so on macOS it starts out
    of the background band: a run that had to restart itself would read a file that may be gone by then."""
    repo = owner_checkout(root)
    options = ["--suite", suite] if suite else []
    command = [sys.executable, str(ALLTESTS_SCRIPT), "--repo", str(repo), "--commit", commit, "--area", area, *options, "--wait"]
    if platform.system() == alltests_host.MACOS:
        return [alltests_host.TASKPOLICY, "-a", *command]
    return command


def start_alltests(root: Path, commit: str, area: str, runner: Callable[..., subprocess.CompletedProcess] = subprocess.run,
                   suite: str = "") -> str:
    """Run the tests of `commit` (the run records the result the gate reads); "" when it recorded one, else why not."""
    command = alltests_command(root, commit, area, suite)
    print(f"alltests gate: commit {commit[:12]} has no alltests result: running {alltests_results.run_words(suite)} (or waiting for the one that runs)", flush=True)
    print("$ " + " ".join(command), flush=True)
    try:
        code = runner(command, cwd=root, check=False).returncode
    except OSError as error:
        return f"cannot start {command[0]}: {error}"
    return "" if code in ALLTESTS_RECORDED else f"alltests.py failed with exit code {code} and recorded nothing (the lines above)"


def start_background_tests(root: Path, area: str, environ: Mapping[str, str] = os.environ,
                           recorded: Callable[[Path, str], dict | None] = recorded_result, running=alltests.running_commit,
                           spawn: Callable[..., subprocess.Popen] = subprocess.Popen, suite: str = "") -> str:
    """After a build: start the test run of HEAD as a process of its own that the caller does not wait for, unless the commit has a
    result that answers for it, a run that gives one is going already, or the branch is never published. The line that says which."""
    branch = current_branch(root, environ)
    head = alltests_results.git(root, "rev-parse", "HEAD")
    if branch.startswith(PRIVATE_BRANCH_PREFIX):
        return f"alltests: not started for {branch}, which is never published"
    record = with_suite(recorded, suite)(root, head)
    if record is not None:
        return f"alltests: commit {head[:12]} has a result already"
    work = alltests_results.default_work_dir(root)
    if with_suite(running, suite)(work) == head:
        return f"alltests: the run of commit {head[:12]} is going already"
    # A suite has a log of its own: a web build of the same commit may be writing the full run's
    log = work / (f"background-{suite}.log" if suite else BACKGROUND_LOG)
    log.parent.mkdir(parents=True, exist_ok=True)
    command = alltests_command(root, head, area, suite)
    try:
        with log.open("w", encoding="utf-8") as stream:
            # A session of its own, so it outlives this command, which ends when the build is handed over
            process = spawn(command, cwd=command[command.index("--repo") + 1], stdin=subprocess.DEVNULL, stdout=stream,
                            stderr=subprocess.STDOUT, start_new_session=True)
    except OSError as error:
        return f"alltests: could not start {alltests_results.run_words(suite)} ({error}); the publish runs it"
    return f"alltests: started {alltests_results.run_words(suite)} of {head[:12]} in the background (pid {process.pid}, log {log})"


def branch_refusal(branch: str) -> str:
    """Why `branch` is never published, or "": a command asks it by itself when it has costlier checks before the gate."""
    if branch.startswith(PRIVATE_BRANCH_PREFIX):
        return f"{branch} is the branch of an entry under review: publish from the base branch"
    return ""


def ignored_folders(root: Path) -> list[Path]:
    """What a build and a publish leave in a tree that no commit holds. Both judge "clean" without the same folders, or a package
    recorded with commits would be refused at its publish."""
    return [root / "build", *(root / folder for folder in alltests.VENV_FOLDERS)]


def check_publish(root: Path, environ: Mapping[str, str] = os.environ, gate=alltests_results.check,
                  tests: Callable[[str], str] | None = None, recorded: Callable[[Path, str], dict | None] = recorded_result,
                  suite: str = "") -> str:
    """Why publishing is refused, or "" when it may go on: never a `todo/` branch, and only a commit with a green test run (the
    full one, or of `suite`). With `tests`, a commit that has no result at all gets it from `tests(commit)` (which says why it
    could not, or ""); a red result is never run again here, since the same commit would fail the same way."""
    refused = branch_refusal(current_branch(root, environ))
    if refused:
        return refused
    ignored = ignored_folders(root)
    gate, recorded = with_suite(gate, suite), with_suite(recorded, suite)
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


def require_build_commit(root: Path, environ: Mapping[str, str] = os.environ) -> str:
    """HEAD of `root`, which has to be the commit the file was built at (`TODO_BUILD_SHA`, when set); a PublishError otherwise."""
    head = alltests_results.git(root, "rev-parse", "HEAD")
    expected = environ.get(BUILD_SHA_VARIABLE)
    if expected and expected != head:
        raise PublishError(f"not published: {root} is at {head[:12]}, the build was made at {expected[:12]}")
    return head


def require_publishable(root: Path, area: str, environ: Mapping[str, str] = os.environ, gate=alltests_results.check,
                        tests: Callable[[Path, str, str], str] = start_alltests,
                        recorded: Callable[[Path, str], dict | None] = recorded_result, suite: str = "") -> None:
    """The gate of a publish of a ready file: `root` is at the commit the file was built at (`TODO_BUILD_SHA`, when set) and that
    commit may be published, after the test run (the full one, or of `suite`) of a commit that has no result. A refusal is a
    PublishError `not published: ...`."""
    require_build_commit(root, environ)
    refused = check_publish(root, environ, gate, tests=lambda commit: with_suite(tests, suite)(root, commit, area), recorded=recorded,
                            suite=suite)
    if refused:
        raise PublishError(f"not published: {refused}")
