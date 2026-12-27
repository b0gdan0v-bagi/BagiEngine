"""The results file of the full test run (`alltests.py`) and the deploy gate that reads it.

The deploy scripts (`tools/web/build_and_deploy.py`, `tools/rooms/build_and_deploy.py`) import this module by path, so it stays
standard library only and knows nothing of the run itself. The file is JSON, one per repository:

    {"format": 1, "repo": "<name>", "results": {"<sha>": {"status": "green" | "red", "preset": ..., "base": ..., "finished": ...,
     "presets": [...], "failed": [...], "failedIn": {"<test>": [...]}, "flaky": [...], "flakyWhy": {"<test>": {"<preset>": "<reason>"}},
     "skipped": [...], "entries": [...], "profile": "none"}},
     "failing": {"<test>": {"since": "<sha>", "entry": "alltests-..."}},
     "suites": {"<suite>": {"results": {...}, "failing": {...}}}}

The top level `results` and `failing` are the ledger of the full run. `presets` lists the test presets a full run ran, `preset`
being the main one; `profile` is written only when the commit declares no profile preset. A record that has neither a profile
preset in `presets` nor that mark does not count as a full run (`is_full_record`). A run of a smaller suite (`--suite`) keeps its own pair under
`suites`, its records naming it in `"suite"`: a checkout of an older engine reads the same file and must never find a suite's green
among the full ones, and a raised format would make it refuse the file.
"""

import json
import os
import subprocess
import sys
import tempfile
from collections.abc import Callable, Sequence
from pathlib import Path
from typing import NamedTuple

FORMAT = 1
HOME_VARIABLE = "BAGI_ALLTESTS_HOME"
DEFAULT_HOME = Path.home() / ".cache" / "bagi-alltests"
RESULTS_FILE_NAME = "results.json"
GREEN = "green"
RED = "red"
# The oldest results are dropped beyond this many commits, so the file of a repository tested for years stays small
MAX_RESULTS = 200
# The uncommitted paths a refusal names; the rest is counted
CHANGES_SHOWN = 5
# The `profile` of a full record whose commit declares no profile preset
NO_PROFILE = "none"
# What tells the test preset of a profile build by its name, the apps' own presets included
PROFILE_MARK = "-profile"
# The script a person runs, relative to the engine folder (`<engine>`: `.` in the engine, `engine` in a game)
SCRIPT = Path("tools") / "alltests" / "alltests.py"


class GitError(Exception):
    """A git command failed; the message is git's."""


def git(repo: Path, *args: str, strip: bool = True) -> str:
    completed = subprocess.run(["git", "-C", str(repo), *args], capture_output=True, text=True, encoding="utf-8", errors="replace", check=False)
    if completed.returncode != 0:
        raise GitError(completed.stderr.strip() or f"git {' '.join(args)} failed with exit code {completed.returncode}")
    return completed.stdout.strip() if strip else completed.stdout


def home() -> Path:
    value = os.environ.get(HOME_VARIABLE)
    return Path(value).expanduser() if value else DEFAULT_HOME


def repo_key(repo: Path) -> str:
    """The name the results of `repo` are kept under: the folder of its main checkout, the same for every worktree of it."""
    common = Path(git(repo, "rev-parse", "--path-format=absolute", "--git-common-dir"))
    # A submodule keeps its repository in <super>/.git/modules/<name>, a bare one in <name>.git
    return common.parent.name if common.name == ".git" else common.name


def default_work_dir(repo: Path) -> Path:
    return home() / repo_key(repo)


def default_results_file(repo: Path) -> Path:
    return default_work_dir(repo) / RESULTS_FILE_NAME


def empty_results(repo_name: str) -> dict:
    return {"format": FORMAT, "repo": repo_name, "results": {}, "failing": {}}


def load(path: Path, repo_name: str = "") -> dict:
    """The file's content, or an empty one when there is no file yet. A file of another format is an error, never overwritten."""
    if not path.is_file():
        return empty_results(repo_name)
    data = json.loads(path.read_text(encoding="utf-8"))
    if data.get("format") != FORMAT:
        raise ValueError(f"{path}: format {data.get('format')!r}, expected {FORMAT}")
    data.setdefault("results", {})
    data.setdefault("failing", {})
    return data


def run_words(suite: str = "") -> str:
    """What the messages of a gate call the run they ask for."""
    return f"the {suite} suite" if suite else "the full test run"


def ledger(data: dict, suite: str = "") -> dict:
    """The `results` and `failing` of `suite`, made on first use; the file itself for the full run ("")."""
    if not suite:
        return data
    return data.setdefault("suites", {}).setdefault(suite, {"results": {}, "failing": {}})


def is_full_record(record: dict) -> bool:
    """Whether a record of the full ledger covered what a full run covers: it names a profile preset among its `presets`, or says
    that its commit declares none."""
    return record.get("profile") == NO_PROFILE or any(PROFILE_MARK in name for name in record.get("presets", []))


def answering(data: dict, commit: str, suite: str = "") -> dict | None:
    """The record that answers for `commit` and `suite`. For the full run only a full record (`is_full_record`): another may
    have left the allocation checks out. A green record of the full ledger holds every suite's tests, so it answers for each,
    full record or not; a red one answers for none, since it may be red only in tests a suite leaves out. A suite's record never
    answers for the full run."""
    full = data.get("results", {}).get(commit)
    if not suite:
        return full if full is not None and is_full_record(full) else None
    if full is not None and full.get("status") == GREEN:
        return full
    return data.get("suites", {}).get(suite, {}).get("results", {}).get(commit)


def save(path: Path, data: dict) -> None:
    """Writes the file through a temp file and a rename, so a reader (a deploy) never sees half of it."""
    for held in (data, *data.get("suites", {}).values()):
        results = held["results"]
        if len(results) > MAX_RESULTS:
            oldest = sorted(results, key=lambda sha: results[sha].get("finished", ""))
            for sha in oldest[: len(results) - MAX_RESULTS]:
                del results[sha]
    path.parent.mkdir(parents=True, exist_ok=True)
    handle, temp = tempfile.mkstemp(dir=path.parent, prefix=path.name, suffix=".tmp")
    with os.fdopen(handle, "w", encoding="utf-8") as stream:
        json.dump(data, stream, indent=1, sort_keys=True)
        stream.write("\n")
    os.replace(temp, path)


class Verdict(NamedTuple):
    green: bool
    commit: str
    message: str


def head_of(source_dir: Path) -> str:
    return git(source_dir, "rev-parse", "--verify", "HEAD^{commit}")


def uncommitted(source_dir: Path, ignored: Sequence[Path] = ()) -> list[str]:
    """What `git status` of `source_dir` reports, as `XY path` lines, except the untracked files inside `ignored`: the folders the
    deploy script writes itself (its stage, the web's dist/), which a deploy before it left behind."""
    top = Path(git(source_dir, "rev-parse", "--show-toplevel")).resolve()
    folders = [folder.resolve() for folder in ignored]
    entries = git(source_dir, "status", "--porcelain=v1", "-z", "--untracked-files=all", strip=False).split("\0")
    changes, index = [], 0
    while index < len(entries):
        entry = entries[index]
        index += 1
        if not entry:
            continue
        code, path = entry[:2], entry[3:]
        if "R" in code or "C" in code:
            index += 1  # -z writes the old path of a rename or a copy as the next entry
        if code == "??" and any((top / path).resolve().is_relative_to(folder) for folder in folders):
            continue
        changes.append(f"{code} {path}")
    return changes


def check(source_dir: Path, results_file: Path | None = None, ignored: Sequence[Path] = (), head: Callable[[Path], str] = head_of,
          changes: Callable[[Path, Sequence[Path]], list[str]] = uncommitted, suite: str = "") -> Verdict:
    """Whether HEAD of `source_dir` has a green full run and the working tree is HEAD, since the deploy scripts build the tree. The
    untracked files inside `ignored` are the scripts' own output and do not count. The message says what the result is and, when it
    is not green, how to get one. With `suite` the record that answers for that suite is judged (`answering`)."""
    try:
        commit = head(source_dir)
        results_file = results_file or default_results_file(source_dir)
    except GitError as error:
        return Verdict(False, "", f"cannot read the commit of {source_dir}: {error}")
    short = commit[:12]
    wanted = run_words(suite)
    skill = f"/alltests suite={suite}" if suite else "/alltests"
    option = f" --suite {suite}" if suite else ""
    how = f"run {wanted} first: {skill}, or python3 <engine>/{SCRIPT.as_posix()} --repo {source_dir} --commit {short}{option}"
    try:
        data = load(results_file)
    except (OSError, ValueError) as error:
        return Verdict(False, commit, f"cannot read the alltests results {results_file}: {error}; {how}")
    result = answering(data, commit, suite)
    if result is None and not suite and commit in data["results"]:
        ran = data["results"][commit].get("presets")
        missing = f"it ran {', '.join(ran)} and no profile preset" if ran else "it does not say which presets ran"
        return Verdict(False, commit, f"the alltests result of commit {short} in {results_file} is not taken: {missing} "
                                      f"(recorded before the full run covered the profile preset, or by an older engine, which has to be updated first); {how}")
    if result is None:
        return Verdict(False, commit, f"commit {short} has no alltests result in {results_file}; {how}")
    if result.get("status") != GREEN:
        failed = ", ".join(result.get("failed", [])) or "unknown"
        red = f"alltests of the {suite} suite" if suite else "alltests"
        return Verdict(False, commit, f"{red} is red for commit {short} (failed: {failed}); fix it, then {how}")
    try:
        changed = changes(source_dir, ignored)
    except GitError as error:
        return Verdict(False, commit, f"cannot read the working tree of {source_dir}: {error}")
    if changed:
        more = f" and {len(changed) - CHANGES_SHOWN} more" if len(changed) > CHANGES_SHOWN else ""
        return Verdict(False, commit, f"alltests is green for commit {short}, but {source_dir} has uncommitted changes ({'; '.join(changed[:CHANGES_SHOWN])}{more}), "
                                      f"and the deploy builds the working tree: commit them, then run {wanted} on that commit")
    presets = ", ".join(result.get("presets") or [result.get("preset", "?")])
    flaky = f"; flaky there: {', '.join(result['flaky'])}" if result.get("flaky") else ""
    return Verdict(True, commit, f"alltests is green for commit {short} ({presets}, {result.get('finished', '?')}){flaky}")


def allows_deploy(verdict: Verdict, skip: bool, dry_run: bool) -> bool:
    """The deploy gate of the deploy scripts: prints the verdict and says whether the deploy goes on. --skip-alltests passes a gate
    that is not green and says so; a dry run only reports it."""
    if verdict.green:
        print(f"alltests gate: {verdict.message}", flush=True)
    elif skip:
        print(f"alltests gate skipped (--skip-alltests), deploying anyway: {verdict.message}", flush=True)
    elif dry_run:
        print(f"alltests gate: --deploy would stop here: {verdict.message}", flush=True)
    else:
        print(f"build_and_deploy.py: {verdict.message} (--skip-alltests deploys anyway)", file=sys.stderr)
        return False
    return True
