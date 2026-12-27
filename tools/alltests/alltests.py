"""The full test run: every test of a repository (the ctest preset `<p>-all`, the `extended` checks included) on a commit of its
base branch, in a worktree and a build folder of its own, with the result kept per commit for the deploy gate.

    python3 tools/alltests/alltests.py                                   # the tip of the local main of this repository
    python3 tools/alltests/alltests.py --commit HEAD                      # the commit HEAD names (the deploy gate's hint)
    python3 tools/alltests/alltests.py --suite apk                        # a smaller set, the test preset <p>-apk, recorded apart
    python3 engine/tools/alltests/alltests.py --repo . --area mahjong     # an app, for itself
    python3 tools/alltests/alltests.py --dry-run                          # the same run; the store and the results file are not written

The steps, in order (each command is printed before it runs; its output goes to <work>/logs/):
  0. on macOS the run leaves the background band that a parent such as a launchd `Background` job puts it in (it may restart
     itself for that, with the same pid) and says its priority (alltests_host.py). From here until it ends, a wait for another
     run included, it holds off the idle sleep of the Mac;
  1. the worktree <work>/worktree of the repository, detached at the commit (made on the first run); every submodule that is
     initialised in the repository is cloned from that local copy, so nothing is fetched from a remote; the repository's .venv
     (and engine/.venv of an app) is linked into it, so the configure finds the Python of the reflection generator;
  2. cmake --preset <p>, cmake --build --preset <p> (every target), ctest --preset <p>-all (<p>-<suite> with --suite), and once
     more with --rerun-failed -j1: a test that passes alone is flaky and not a failure, unless it crashed. A full run does the
     same again with the profile preset of the OS (PROFILE_PRESETS; it counts the allocations) when
     the commit declares its test preset (with the profile preset as <p>, again with the default one of the OS); the second
     preset's logs go to <work>/logs/<preset>/, and a name that fails in either preset is failed;
  3. the result of the commit goes to <work>/results.json (alltests_results.py), which the deploy scripts read; a suite's result
     is kept apart from the full run's and passes no gate that asks for the full run;
  4. each failure adds or updates the todo entry alltests-<test> (alltests-<area>-<test> for an area other than engine; actor alltests): the range of commits since the last green run
     and the failure text. A failing build is alltests-build. An entry the store does not take (it cannot be used, or it refuses the
     write) is left as <work>/logs/entries/<id>.md (entries-<suite>/ in a suite run), and the result is recorded all the same. A flaky test
     files its entry too, in a green run as well; a run with nothing failed or flaky calls no store.
<work> is ~/.cache/bagi-alltests/<repository> (BAGI_ALLTESTS_HOME moves the parent; --work-dir names another).
Exit code 0 green, 3 red, 1 an error (no result is recorded). Standard library only, Python 3.10+. Never fetches, pulls or pushes.
"""

import argparse
import ctypes
import datetime
import hashlib
import html
import json
import os
import platform
import re
import shlex
import shutil
import subprocess
import sys
import time
from pathlib import Path
from typing import NamedTuple

sys.path.insert(0, str(Path(__file__).resolve().parent))
# Appended, so that a module of runlog never shadows one of the program that imports this file
sys.path.append(str(Path(__file__).resolve().parents[1] / "runlog"))
sys.path.append(str(Path(__file__).resolve().parents[1] / "artgen"))
sys.path.append(str(Path(__file__).resolve().parents[1] / "common"))

import alltests_host as host  # noqa: E402
import alltests_results as results  # noqa: E402
from alltests_results import GitError, git  # noqa: E402
import parsers  # noqa: E402
from artgen_gpu_lock import FileLock  # noqa: E402
from bagi_files import remove_tree  # noqa: E402

TOOLS_DIR = Path(__file__).resolve().parents[1]
TODO_SCRIPT = TOOLS_DIR / "todo" / "todo.py"
ACTOR = "alltests"
ENTRY_PREFIX = "alltests-"
# The titles of a test's entry: failed, flaky
OWN_TITLES = ("alltests: {} fails", "alltests: {} is flaky")
STORE_REFUSED_EXIT = 2  # todo.py: the store refused (no such entry, a stale version, no right)
STORE_TIMEOUT_S = 120  # a hung call must not hang the run; the first call of a checkout also downloads the served CLI
DRAFTS_FOLDER = "entries"  # in the logs folder
DEFAULT_BASE = "main"
DEFAULT_AREA = "engine"
DEFAULT_PRESETS = {"Darwin": "macos-debug", "Windows": "windows-clang-debug"}
# What a full run builds and tests after its main preset: the build that counts allocations, so the checks of them run
PROFILE_PRESETS = {"Darwin": "macos-profile", "Windows": "windows-clang-profile-editor"}
PRESETS_FILE = "CMakePresets.json"
# The test preset of the full run is <preset>-all, so no suite takes the name
FULL_RUN_PRESET = "all"
SUITE_NAME = re.compile(r"[a-z0-9][a-z0-9-]*")
EXIT_GREEN, EXIT_ERROR, EXIT_RED = 0, 1, 3
# The pseudo test names of a run that did not reach the tests
BUILD_FAILURE = "<build>"
MANY_FAILURES = "<many>"
SPECIAL_IDS = {BUILD_FAILURE: "build", MANY_FAILURES: "many-failures"}
# More failing tests than this are one broken thing more often than many: one entry lists them instead of one entry each
DEFAULT_MAX_ENTRIES = 10
LOCK_FILE = "alltests.lock"
# Added to the lock's name: the file whose OS lock makes the holder unique. Not the lock file itself, as a Windows lock is
# mandatory and would stop its readers.
LOCK_GUARD_SUFFIX = ".guard"
# How often a run started with --wait looks whether the run ahead of it has ended
WAIT_POLL_S = 5.0
# Win32: the least right to ask a process anything, the exit code of one that has not ended, and the refusal to open one that exists
PROCESS_QUERY_LIMITED_INFORMATION = 0x1000
STILL_ACTIVE = 259
ERROR_ACCESS_DENIED = 5
# An entry id is letters, digits, '_' and '-' (tools/todo/CLAUDE.md); a long test name is cut and keeps a hash, so two stay apart
MAX_ID_LENGTH = 80
ID_HASH_LENGTH = 8
FAILURE_TEXT_LINES = 60
RANGE_LOG_LINES = 30
MANY_NAMES_LISTED = 50
# Where cmake/BagiEngine.cmake looks for the venv Python of the reflection generator (`<engine>/.venv`): the root of the engine, and
# engine/ of a game. A worktree has none of them, and the Python cmake falls back to can lack the generator's packages.
VENV_FOLDERS = (Path(".venv"), Path("engine") / ".venv")
JUNIT_CASE = re.compile(r"<testcase\b(?P<attributes>[^>]*?)(?:/>|>(?P<content>.*?)</testcase>)", re.S)
JUNIT_ATTRIBUTE = re.compile(r'(\w+)="([^"]*)"')
JUNIT_OUTPUT = re.compile(r"<system-out>(.*?)</system-out>", re.S)
JUNIT_LABELS = re.compile(r'<property\s+name="cmake_labels"\s+value="([^"]*)"')
# ctest's status of a test that did not run: a skip (SKIP_RETURN_CODE, DISABLED) or a missing requirement
JUNIT_NOT_RUN = {"notrun", "disabled"}
SMOKE_LABEL = "smoke"
# A smoke test proves that a product starts; it skips (exit 77) when the product or its Python is missing, which a full run must not pass
SMOKE_SKIPPED = "skipped (exit 77): a smoke test that skips found no product or no Python, so the full run proved nothing of it"
# A skip with this line in the output has its product and lacks something of the machine (a GPU backend), so it stays a skip
UNAVAILABLE_SKIP = re.compile(r"^SKIPPED: not available on this machine", re.M)


class RunError(Exception):
    """The run cannot go on; the message says why. Nothing is recorded."""


class StoreUnavailable(Exception):
    """The todo CLI cannot be used; the message says why."""


class StoreRefused(Exception):
    """The store refused to write one entry; the message says why."""


class Tools(NamedTuple):
    cmake: list[str]
    ctest: list[str]
    todo: list[str]


class Flake(NamedTuple):
    """A failure that did not come back: ctest's reason and the output of the run that failed."""

    reason: str
    text: str


class Outcome(NamedTuple):
    status: str
    failed: list[str]
    flaky: dict[str, Flake]
    tests: int
    texts: dict[str, str]
    skipped: list[str]
    # The names that passed at the first go
    passed: list[str]
    # The names that crashed in either run
    crashed: set[str]
    # The cases skipped inside the entries of the first go, by reason (parsers.skip_counts)
    skipped_cases: dict[str, int]


class Merged(NamedTuple):
    """The outcomes of a run's presets taken together. A preset here is a configure preset."""

    status: str
    failed: list[str]
    flaky: list[str]
    tests: int
    # Each failed name: the output of every preset it failed in
    failures: dict[str, dict[str, str]]
    # Each flaky name: what every preset it was flaky in saw
    flakes: dict[str, dict[str, Flake]]
    skipped: list[str]
    outcomes: dict[str, Outcome]


class Junit(NamedTuple):
    """The names are ctest's, but a gtest shard is known by its cases, `<Exe>:<Suite.Case>`, since a changed case count moves a
    case to another shard. A failed shard keeps its own name only when no case of its output can be named."""

    failed: list[str]
    # The ctest entries
    tests: int
    texts: dict[str, str]
    skipped: list[str]
    # The skipped tests labelled `smoke`, with their output
    smoke_skipped: dict[str, str]
    passed: list[str]
    # ctest's reason for each failed name
    reasons: dict[str, str]
    # The failed names that ended their process rather than an assertion (parsers.failure_kind)
    crashed: set[str]
    # `(case, reason)` of parsers.skipped_cases
    skipped_cases: list[tuple[str, str]]


def now() -> str:
    return datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


def split_command(text: str) -> list[str]:
    if os.name != "nt":
        return shlex.split(text)
    # The quotes of shlex.join are taken off and a backslash stays: it is the separator of a Windows path, not an escape
    lexer = shlex.shlex(text, posix=True, punctuation_chars=False)
    lexer.whitespace_split, lexer.escape, lexer.commenters = True, "", ""
    return list(lexer)


def ctest_preset(preset: str, suite: str = "") -> str:
    return f"{preset}-{suite or FULL_RUN_PRESET}"


def declares_test_preset(root: Path, name: str) -> bool:
    """Whether `root` declares a visible test preset `name` in CMakePresets.json or a file that one includes; anything unreadable
    declares nothing. CMakeUserPresets.json is not read: the worktree of a test run has none."""
    pending, seen = [root / PRESETS_FILE], set()
    while pending:
        file = pending.pop().resolve()
        if file in seen:
            continue
        seen.add(file)
        try:
            presets = json.loads(file.read_text(encoding="utf-8"))
            if any(entry.get("name") == name and not entry.get("hidden") for entry in presets.get("testPresets", [])):
                return True
            pending += [file.parent / included for included in presets.get("include", [])]
        except (OSError, ValueError, AttributeError, TypeError):
            continue
    return False


def profile_preset(worktree: Path) -> str:
    """The profile preset of this OS when the commit that `worktree` is at declares its test preset, else ""."""
    profile = PROFILE_PRESETS.get(platform.system(), "")
    return profile if profile and declares_test_preset(worktree, ctest_preset(profile)) else ""


def run_presets(worktree: Path, preset: str, suite: str) -> list[str]:
    """The configure presets of a run of the commit that `worktree` is at, the main one first."""
    profile = "" if suite else profile_preset(worktree)
    if not profile:
        return [preset]
    # The gate asks for both builds, so a run that names the profile preset adds the default one
    return [preset, DEFAULT_PRESETS[platform.system()] if preset == profile else profile]


def entry_prefix(area: str) -> str:
    """The ids of the store are global, so an area other than the engine's is part of the id: an app's failure never lands in the
    entry of another repository. The engine's ids stay `alltests-<test>`, so its open entries keep working."""
    if area == DEFAULT_AREA:
        return ENTRY_PREFIX
    return ENTRY_PREFIX + re.sub(r"[^A-Za-z0-9_-]+", "-", area).strip("-") + "-"


def entry_id(test: str, area: str = DEFAULT_AREA) -> str:
    slug = SPECIAL_IDS.get(test) or re.sub(r"[^A-Za-z0-9_-]+", "-", test).strip("-") or "unnamed"
    name = entry_prefix(area) + slug
    if len(name) > MAX_ID_LENGTH:
        digest = hashlib.sha1(test.encode("utf-8")).hexdigest()[:ID_HASH_LENGTH]
        name = name[: MAX_ID_LENGTH - ID_HASH_LENGTH - 1].rstrip("-") + "-" + digest
    return name


def tail(text: str, lines: int = FAILURE_TEXT_LINES) -> str:
    return "\n".join(text.rstrip().splitlines()[-lines:])


# --- The worktree --------------------------------------------------------------------------------------------------------------


def run_logged(command: list[str], cwd: Path, log: Path, show: bool = False) -> int:
    """`show`: the output goes line by line to this program's own too."""
    print(f"+ ({cwd}) {shlex.join(command)} > {log}", flush=True)
    log.parent.mkdir(parents=True, exist_ok=True)
    with log.open("wb") as stream:
        try:
            if not show:
                return subprocess.run(command, cwd=cwd, stdout=stream, stderr=subprocess.STDOUT, check=False).returncode
            with subprocess.Popen(command, cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT) as process:
                for line in process.stdout:
                    stream.write(line)
                    # A piped stdout on Windows takes only the locale's characters, and a print that cannot ends the run
                    own = sys.stdout.encoding or "utf-8"
                    print(line.decode("utf-8", "replace").encode(own, "replace").decode(own), end="", flush=True)
            return process.returncode
        except OSError as error:
            raise RunError(f"cannot start `{command[0]}`: {error}") from error


def git_step(repo: Path, *args: str) -> str:
    print(f"+ git -C {repo} {shlex.join(args)}", flush=True)
    return git(repo, *args)


def update_worktree(repo: Path, worktree: Path, commit: str) -> None:
    """The worktree of `repo` at `commit`, detached: it holds no branch, so the owner's checkout can still switch to the base."""
    if (worktree / ".git").exists():
        own = Path(git(repo, "rev-parse", "--path-format=absolute", "--git-common-dir")).resolve()
        theirs = Path(git(worktree, "rev-parse", "--path-format=absolute", "--git-common-dir")).resolve()
        if own != theirs:
            raise RunError(f"{worktree} is a worktree of another repository ({theirs}); name another --work-dir")
        git_step(worktree, "checkout", "--quiet", "--force", "--detach", commit)
    else:
        if worktree.exists() and any(worktree.iterdir()):
            raise RunError(f"{worktree} exists and is not a worktree of {repo}: remove it or name another --work-dir")
        # -f: a worktree folder deleted by hand is still registered until `git worktree prune`
        git_step(repo, "worktree", "add", "--quiet", "-f", "--detach", str(worktree), commit)
    sync_submodules(repo, worktree)
    link_venvs(repo, worktree)


def link_venvs(repo: Path, worktree: Path) -> None:
    """Each venv of `repo` that the build looks for is linked into the worktree, as the loop's workers share theirs.

    A venv the worktree already has, or a link that leads to one, is kept; a link that leads nowhere is made again; a folder whose
    parent is not in the worktree (an app whose engine/ is not initialised) is left out."""
    for folder in VENV_FOLDERS:
        origin, target = repo / folder, worktree / folder
        if not origin.is_dir() or target.exists() or not target.parent.is_dir():
            continue
        if target.is_symlink():
            target.unlink()
        print(f"+ ln -s {origin} {target}", flush=True)
        target.symlink_to(origin, target_is_directory=True)


def submodule_paths(root: Path) -> list[str]:
    if not (root / ".gitmodules").is_file():
        return []
    try:
        lines = git(root, "config", "-f", ".gitmodules", "--get-regexp", r"^submodule\..*\.path$")
    except GitError:
        return []
    return [line.split(" ", 1)[1] for line in lines.splitlines() if " " in line]


def sync_submodules(source: Path, dest: Path) -> None:
    """Every submodule initialised in `source` is checked out in `dest` at the commit `dest` records, cloned from `source`'s copy.

    The clone is local (hard links), so a submodule commit that is not on this machine is an error, never a fetch."""
    for path in submodule_paths(dest):
        entry = git(dest, "ls-tree", "HEAD", "--", path).split()
        if len(entry) < 3 or entry[1] != "commit":
            continue
        commit, origin, target = entry[2], source / path, dest / path
        if not (origin / ".git").exists():
            print(f"submodule {path}: not initialised in {source}, left out", flush=True)
            continue
        if (target / ".git").exists() and not has_commit(target, commit):
            remove_tree(target)
        if not (target / ".git").exists():
            if target.exists():
                remove_tree(target)
            git_step(dest, "clone", "--quiet", "--no-checkout", str(origin), str(target))
        if not has_commit(target, commit):
            raise RunError(f"submodule {path}: commit {commit[:12]} is not in {origin}: update it there (git submodule update)")
        git_step(target, "checkout", "--quiet", "--force", "--detach", commit)
        sync_submodules(origin, target)


def has_commit(repo: Path, commit: str) -> bool:
    try:
        git(repo, "cat-file", "-e", f"{commit}^{{commit}}")
    except GitError:
        return False
    return True


# --- The build and the tests -----------------------------------------------------------------------------------------------------


def read_junit(path: Path) -> Junit:
    """The failed names in the file's order, the count of tests, the output of each failed one, the skipped names, with their
    output the skipped smoke tests that fail a run, and the passed names. The output of a case is its own lines of its shard's.

    Read with patterns rather than an XML parser: ctest writes a fixed form, and the parser needs pyexpat, which a Homebrew Python
    can lack (a library of the OS older than the one it was built against)."""
    if not path.is_file():
        raise RunError(f"ctest wrote no {path.name}: see the log beside it")
    entries = list(JUNIT_CASE.finditer(path.read_text(encoding="utf-8", errors="replace")))
    junit = Junit([], len(entries), {}, [], {}, [], {}, set(), [])
    for match in entries:
        attributes = {key: html.unescape(value) for key, value in JUNIT_ATTRIBUTE.findall(match["attributes"])}
        content = match["content"] or ""
        name = attributes.get("name", "")
        output = JUNIT_OUTPUT.search(content)
        text = html.unescape(output[1]) if output else ""
        shard = parsers.GTEST_SHARD_ENTRY.match(name)
        cases = [(f"{shard['exe']}:{case}", case, result) for case, _, result in parsers.gtest_cases(text)] if shard else []
        if attributes.get("status") == "fail" or "<failure" in content or "<error" in content:
            message = parsers.JUNIT_FAILURE_MESSAGE.search(content)
            reason = html.unescape(message[1]) if message else "Failed"
            kind = parsers.failure_kind(reason, text)
            blocks = parsers.gtest_blocks(text) if cases else {}
            failed = {full: blocks.get(case, "") for full, case, result in cases if result == "failed"}
            running = parsers.gtest_running(text) if cases else None
            # A shard that crashed or timed out between two cases, or at its exit, has no case that says so
            if not failed or (cases and running is None and kind != "failed"):
                failed[name] = text
            if kind == "crash":
                junit.crashed.add(f"{shard['exe']}:{running}" if running is not None else name)
            junit.failed.extend(failed)
            junit.texts.update(failed)
            junit.reasons.update(dict.fromkeys(failed, reason))
        elif attributes.get("status") in JUNIT_NOT_RUN or "<skipped" in content:
            junit.skipped.append(name)
            labels = JUNIT_LABELS.search(content)
            if labels and SMOKE_LABEL in html.unescape(labels[1]).split(";") and not UNAVAILABLE_SKIP.search(text):
                junit.smoke_skipped[name] = text
        else:
            junit.passed.append(name)
        junit.passed.extend(full for full, _, result in cases if result == "passed")
        junit.skipped_cases.extend(parsers.skipped_cases(name, text))
    return junit


def build_and_test(tools: Tools, worktree: Path, preset: str, logs: Path, suite: str = "", show: bool = False) -> Outcome:
    for name in ("ctest.xml", "rerun.xml"):
        (logs / name).unlink(missing_ok=True)
    for step, command in (("configure", [*tools.cmake, "--preset", preset]), ("build", [*tools.cmake, "--build", "--preset", preset])):
        if run_logged(command, worktree, logs / f"{step}.log", show):
            text = (logs / f"{step}.log").read_text(encoding="utf-8", errors="replace")
            return Outcome(results.RED, [BUILD_FAILURE], {}, 0, {BUILD_FAILURE: f"$ {shlex.join(command)}\n{tail(text)}"}, [], [], set(), {})
    test_preset = ctest_preset(preset, suite)
    # Whole outputs: the cases of a shard are read from them
    whole = [part for option in parsers.CTEST_OUTPUT_OPTIONS for part in (option, str(parsers.CTEST_OUTPUT_LIMIT_BYTES))]
    ctest = [*tools.ctest, "--preset", test_preset, *whole]
    code = run_logged([*ctest, "--output-junit", str(logs / "ctest.xml")], worktree, logs / "ctest.log", show)
    first = read_junit(logs / "ctest.xml")
    # A suite is a filter a repository writes: one that matches nothing would be a green that tested nothing
    if suite and not first.tests:
        raise RunError(f"the test preset {test_preset} ran no test: see its filter and {logs / 'ctest.log'}")
    if code and not first.failed:
        raise RunError(f"ctest failed with exit code {code} and no failed test: {tail((logs / 'ctest.log').read_text(encoding='utf-8', errors='replace'), 10)}")
    # A skipped smoke test is a failure of its own: it is not run again, as nothing on the machine changes between the two runs
    smoke = {name: f"{SMOKE_SKIPPED}\n{text}" for name, text in first.smoke_skipped.items()}
    skipped_cases = parsers.skip_counts(first.skipped_cases)
    if not first.failed:
        return Outcome(results.RED if smoke else results.GREEN, list(smoke), {}, first.tests, smoke, first.skipped, first.passed, set(),
                       skipped_cases)
    # Once more, one at a time: a case that is only slow under the load of a full run passes here
    run_logged([*ctest, "--rerun-failed", "-j1", "--output-junit", str(logs / "rerun.xml")], worktree, logs / "rerun.log", show)
    again = read_junit(logs / "rerun.xml")
    # A crash is never cleared. Another failure of the first go is flaky only by passing now; one that shows only now is flaky when
    # it passed at the first go and failed when it did not run then (a crash or a timeout before it).
    crashed = first.crashed | again.crashed
    failed, flaky = [], {}
    for name in dict.fromkeys(first.failed + again.failed):
        seen, other = (first, again) if name in first.failed else (again, first)
        if name not in crashed and name in other.passed:
            flaky[name] = Flake(seen.reasons[name], seen.texts[name])
        else:
            failed.append(name)
    # The second output is the one filed, where it shows the failure
    texts = {name: again.texts[name] if name in again.failed else first.texts[name] for name in failed}
    failed += list(smoke)
    return Outcome(results.RED if failed else results.GREEN, failed, flaky, first.tests, {**texts, **smoke}, first.skipped, first.passed,
                   crashed, skipped_cases)


def merge(outcomes: dict[str, Outcome]) -> Merged:
    """`outcomes` by configure preset. A name that failed in one preset is failed, also when another passed it or found it flaky."""
    failures: dict[str, dict[str, str]] = {}
    for preset, outcome in outcomes.items():
        for name in outcome.failed:
            failures.setdefault(name, {})[preset] = outcome.texts.get(name, "")
    flaky = dict.fromkeys(name for outcome in outcomes.values() for name in outcome.flaky if name not in failures)
    flakes = {name: {preset: outcome.flaky[name] for preset, outcome in outcomes.items() if name in outcome.flaky} for name in flaky}
    skipped = dict.fromkeys(name for outcome in outcomes.values() for name in outcome.skipped)
    status = results.RED if any(outcome.status == results.RED for outcome in outcomes.values()) else results.GREEN
    tests = sum(outcome.tests for outcome in outcomes.values())
    return Merged(status, list(failures), list(flaky), tests, failures, flakes, list(skipped), outcomes)


# --- The todo entries ----------------------------------------------------------------------------------------------------------


def last_green(repo: Path, data: dict, commit: str, suite: str = "") -> str | None:
    """The newest green commit that is an ancestor of `commit`: of the full runs, and for a suite of its own runs too. For the full
    run only a full record is a green (`results.is_full_record`)."""
    ledgers = [data, results.ledger(data, suite)] if suite else [data]
    greens = sorted(((r.get("finished", ""), sha) for held in ledgers for sha, r in held["results"].items()
                     if r.get("status") == results.GREEN and sha != commit and (suite or results.is_full_record(r))), reverse=True)
    for _, sha in greens:
        try:
            git(repo, "merge-base", "--is-ancestor", sha, commit)
        except GitError:
            continue
        return sha
    return None


def commit_range(repo: Path, green: str | None, commit: str) -> str:
    if green is None:
        return "- Commits since the last green run: none is recorded for an ancestor of this commit, so the range is unknown."
    count = git(repo, "rev-list", "--count", f"{green}..{commit}")
    log = git(repo, "log", "--no-decorate", f"--max-count={RANGE_LOG_LINES}", "--format=%h %s", f"{green}..{commit}")
    lines = [f"- Commits since the last green run (`{green[:12]}..{commit[:12]}`, {count}):"]
    lines += [f"  - `{line.split(' ', 1)[0]}` {line.split(' ', 1)[1] if ' ' in line else ''}" for line in log.splitlines()]
    return "\n".join(lines)


def fenced(text: str) -> str:
    longest = max((len(run) for run in re.findall(r"`+", text)), default=0)
    fence = "`" * max(3, longest + 1)
    return f"{fence}text\n{text}\n{fence}"


class Context(NamedTuple):
    repo: Path
    repo_name: str
    commit: str
    preset: str
    base: str
    area: str
    tools: Tools
    dry_run: bool
    drafts: Path
    suite: str = ""  # "" is the full run


def quoted_presets(presets: list[str], suite: str) -> str:
    return ", ".join(f"`{ctest_preset(preset, suite)}`" for preset in presets)


def reproduce(test: str, preset: str, suite: str) -> str:
    build = f"cmake --preset {preset} && cmake --build --preset {preset}"
    # A case of a gtest shard is `<Exe>:<Suite.Case>` (Junit); no ctest name of the repository holds a colon
    exe, _, case = test.partition(":")
    if case:
        return f"- Reproduce: `{build}` on that commit, then `bin/{exe} --gtest_filter='{case}'` from `build/{preset}`."
    return (f"- Reproduce: `{build} && ctest --preset {ctest_preset(preset, suite)} -R '^{re.escape(test)}$' "
            "--output-on-failure` on that commit.")


def output_blocks(test: str, texts: dict[str, str], suite: str) -> list[str]:
    blocks = []
    for preset, text in texts.items():
        label = preset if test == BUILD_FAILURE else ctest_preset(preset, suite)
        blocks += [f"`{label}`:", "", fenced(tail(text) or "(no output)"), ""]
    return blocks


def flaky_text(context: Context, test: str, flakes: dict[str, Flake]) -> tuple[str, str]:
    """The title and the body of the entry of a flaky `test`; `flakes` by configure preset."""
    suite, presets = context.suite, list(flakes)
    run_words = f"the `{suite}` suite run" if suite else "the full test run"
    reasons = ", ".join(f"`{flake.reason}` (`{ctest_preset(preset, suite)}`)" for preset, flake in flakes.items())
    body = "\n".join([
        f"**What is wrong:** `{test}` is flaky: it failed once and passed once in {run_words} ({quoted_presets(presets, suite)}) of "
        f"`{context.repo_name}` at `{context.commit[:12]}`.",
        "",
        f"- ctest's reason: {reasons}.",
        f"- Last seen at `{context.commit[:12]}` ({now()}, base `{context.base}`).",
        *[reproduce(test, preset, suite) for preset in presets],
        "- Filed by `alltests` (`tools/alltests/CLAUDE.md`): a flaky failure leaves the run green; the next one updates this entry.",
        "",
        f"**Failure text** (the last {FAILURE_TEXT_LINES} lines of the run that failed):",
        "",
        *output_blocks(test, {preset: flake.text for preset, flake in flakes.items()}, suite),
    ])
    return OWN_TITLES[1].format(test), body


def entry_text(context: Context, test: str, since: str, texts: dict[str, str], range_text: str, outcome: Merged) -> tuple[str, str]:
    """The title and the body of the entry of `test`; `texts` is its output in each preset it failed in."""
    short, suite, presets = context.commit[:12], context.suite, list(texts)
    run_words = f"the `{suite}` suite run" if suite else "the full test run"
    build = {preset: f"cmake --preset {preset} && cmake --build --preset {preset}" for preset in presets}
    if test == BUILD_FAILURE:
        title = f"alltests: the build of {' and '.join(presets)} fails"
        listed = " and ".join(f"`{preset}`" for preset in presets)
        wrong = f"the build of {listed} (configure or build) fails in {run_words} of `{context.repo_name}` at `{short}`."
        again = [f"- Reproduce: `{build[preset]}` on that commit." for preset in presets]
    elif test == MANY_FAILURES:
        names = outcome.failed
        title = f"alltests: {len(names)} tests fail"
        listed = ", ".join(f"`{name}` ({quoted_presets(list(outcome.failures[name]), suite)})" for name in names[:MANY_NAMES_LISTED])
        wrong = f"{len(names)} tests fail in {run_words} ({quoted_presets(presets, suite)}) of `{context.repo_name}` at `{short}`: {listed}."
        again = [f"- Reproduce: `{build[preset]} && ctest --preset {ctest_preset(preset, suite)}` on that commit; "
                 "so many failures are usually one cause." for preset in presets]
    else:
        title = OWN_TITLES[0].format(test)
        wrong = f"`{test}` fails in {run_words} ({quoted_presets(presets, suite)}) of `{context.repo_name}` at `{short}`."
        if any(test in outcome.outcomes[preset].crashed for preset in presets):
            wrong += " It crashed, which a pass of the second run does not clear."
        # A preset whose build failed says nothing about the test
        others = {preset: held for preset, held in outcome.outcomes.items() if preset not in texts and BUILD_FAILURE not in held.failed}
        passed = [preset for preset, held in others.items() if test in held.passed]
        flaky = [preset for preset, held in others.items() if test in held.flaky]
        not_run = [preset for preset in others if preset not in passed + flaky]
        for words, named in (("It does not fail with", passed), ("It is flaky with", flaky), ("It was not run with", not_run)):
            if named:
                wrong += f" {words} {quoted_presets(named, suite)}."
        again = [reproduce(test, preset, suite) for preset in presets]
    body = "\n".join([
        f"**What is wrong:** {wrong}",
        "",
        f"- First seen failing at `{since[:12]}`; last at `{short}` ({now()}, base `{context.base}`).",
        range_text,
        *again,
        "- Filed by `alltests` (`tools/alltests/CLAUDE.md`): the next failure of the same test updates this entry; a green run does not close it.",
        "",
        f"**Failure text** (the last {FAILURE_TEXT_LINES} lines, of the second run where it fails there):",
        "",
        *output_blocks(test, texts, suite),
    ])
    return title, body


def last_line(done: subprocess.CompletedProcess) -> str:
    """The last line the CLI printed: its loader may put a warning before the error."""
    lines = ((done.stderr or "").strip() or (done.stdout or "").strip()).splitlines()
    return lines[-1] if lines else f"exit code {done.returncode}"


def todo(context: Context, *args: str, body: str | None = None) -> subprocess.CompletedProcess:
    """One call of the todo CLI, which ends with 0 or with the store's refusal; anything else raises StoreUnavailable."""
    command = [*context.tools.todo, "--actor", ACTOR, *args]
    try:
        done = subprocess.run(command, cwd=context.repo, input=body, capture_output=True, text=True, encoding="utf-8", errors="replace", check=False, timeout=STORE_TIMEOUT_S)
    except subprocess.TimeoutExpired:
        raise StoreUnavailable(f"the todo CLI gave no answer within {STORE_TIMEOUT_S} s") from None
    except (OSError, ValueError) as error:
        raise StoreUnavailable(f"the todo CLI cannot be run: {error}") from None
    if done.returncode not in (0, STORE_REFUSED_EXIT):
        raise StoreUnavailable(last_line(done))
    return done


def file_entry(context: Context, test: str, title: str, body: str) -> str:
    """Adds the entry, or updates the one of an earlier failure (reopened when it was closed). Returns what was done."""
    entry = entry_id(test, context.area)
    shown = todo(context, "show", entry, "--json")
    if shown.returncode == STORE_REFUSED_EXIT:
        args = ["add", entry, "--area", context.area, "--title", title, "--body-file", "-"]
        done = "filed"
    else:
        try:
            data = json.loads(shown.stdout or "")
        except ValueError:
            raise StoreUnavailable(f"todo show {entry} printed no JSON: {last_line(shown)}") from None
        data = data.get("entry", data)
        if data.get("area", context.area) != context.area:
            # Not ours to write (a name that two areas' ids reach, or an entry filed by hand): the run keeps a draft
            raise StoreRefused(f"{entry} belongs to the area {data['area']}, not {context.area}; it is left as it is")
        args = ["edit", entry, "--body-file", "-"]
        # A title of this script follows what the test does now; one that a person wrote stays
        if data.get("title") != title and data.get("title") in [own.format(test) for own in OWN_TITLES]:
            args += ["--title", title]
        if str(data.get("version", "")):
            args += ["--expected-version", str(data["version"])]
        done = "updated"
        if data.get("status") == "closed":
            args += ["--status", "open"]
            done = "reopened"
    if context.dry_run:
        print(f"would run: todo --actor {ACTOR} {shlex.join(args)} <<body ({len(body.splitlines())} lines)", flush=True)
        return f"{done} (dry run)"
    written = todo(context, *args, body=body)
    if written.returncode != 0:
        raise StoreRefused(last_line(written))
    return done


def write_draft(folder: Path, entry: str, title: str, body: str) -> None:
    folder.mkdir(parents=True, exist_ok=True)
    (folder / f"{entry}.md").write_text(f"# {title}\n\n{body}", encoding="utf-8")


def file_entries(context: Context, data: dict, outcome: Merged, max_entries: int) -> list[str]:
    """Files the failures of the run and marks them failing in the run's ledger of `data`, and files up to `max_entries` of its flaky
    names, which are not marked; returns one line per entry.

    The store never ends the run: an entry it does not take becomes a draft, and once it cannot be used it is not asked again."""
    failing = results.ledger(data, context.suite)["failing"]
    failed = outcome.failed
    if len(failed) > max_entries:
        failed = [MANY_FAILURES]
    green = last_green(context.repo, data, context.commit, context.suite)
    range_text = commit_range(context.repo, green, context.commit)
    shutil.rmtree(context.drafts, ignore_errors=True)
    done, drafted = [], []
    unavailable, refusal = "", ""

    def file_or_draft(test: str, title: str, body: str) -> None:
        nonlocal unavailable, refusal
        entry = entry_id(test, context.area)
        what = ""
        if not unavailable:
            try:
                what = file_entry(context, test, title, body)
            except StoreUnavailable as error:
                unavailable = str(error)
            except StoreRefused as error:
                refusal = refusal or str(error)
        if not what:
            write_draft(context.drafts, entry, title, body)
            drafted.append(entry)
            what = "not filed"
        done.append(f"{entry} ({what})")

    for test in failed:
        since = failing.get(test, {}).get("since", context.commit)
        if test == MANY_FAILURES:
            listed = {preset: "\n".join(name for name in outcome.failed if preset in outcome.failures[name]) for preset in outcome.outcomes}
            texts = {preset: names for preset, names in listed.items() if names}
        else:
            texts = outcome.failures[test]
        file_or_draft(test, *entry_text(context, test, since, texts, range_text, outcome))
        failing[test] = {"since": since, "entry": entry_id(test, context.area)}
    for test in outcome.flaky[:max_entries]:
        file_or_draft(test, *flaky_text(context, test, outcome.flakes[test]))
    if len(outcome.flaky) > max_entries:
        print(f"alltests: no entry for the flaky tests past --max-entries: {', '.join(outcome.flaky[max_entries:])}", flush=True)
    if drafted:
        why = f"the todo store cannot be used: {unavailable}" if unavailable else f"the todo store refused: {refusal}"
        print(f"alltests: not filed: {', '.join(drafted)} ({why}); drafts in {context.drafts}, file them with /todo-add", flush=True)
    return done


def forget_passing(ledger: dict, outcome: Merged, max_entries: int) -> None:
    """Only what failed in this run stays failing (its first failure is kept for the entry); after a broken build of any preset
    nothing is known about that preset's tests, so nothing is dropped."""
    if BUILD_FAILURE in outcome.failed:
        return
    filed = set(outcome.failed) if len(outcome.failed) <= max_entries else {MANY_FAILURES}
    for test in list(ledger["failing"]):
        if test not in filed:
            del ledger["failing"][test]


# --- The run ----------------------------------------------------------------------------------------------------------------------


def read_lock(path: Path) -> tuple[int, str, str]:
    """The pid, the commit and the suite ("" for a full run) of the run that holds the lock file; (0, "", "") when there is none or
    it cannot be read. An older run wrote only its pid, or no third line."""
    try:
        lines = [line.strip() for line in path.read_text(encoding="utf-8").splitlines()]
    except OSError:
        return 0, "", ""
    pid, commit, suite = (lines + ["", "", ""])[:3]
    try:
        return int(pid or 0), commit, suite
    except ValueError:
        return 0, "", ""


def pause(seconds: float) -> None:
    time.sleep(seconds)


def running_commit(work: Path, suite: str = "") -> str | None:
    """The commit a live run of the work folder tests ("" when its lock does not say), when that run's result can answer for
    `suite`: a full run or one of the suite. None when no such run is going."""
    pid, commit, running = read_lock(work / LOCK_FILE)
    return commit if pid and running in ("", suite) and pid_alive(pid) else None


class Lock:
    """One run per work folder: the worktree and the build folder are shared by every run of the repository. With `wait`, a
    second run waits for the first to end instead of failing (an APK build's run in the background and Publish meet here).

    The holder is whoever has the OS lock of the guard file, for as long as it lives. The lock file says who that is, is written
    and removed only under the guard, and alone also holds the folder while its process lives: a run of an older engine takes
    no guard."""

    def __init__(self, path: Path, commit: str = "", wait: bool = False, *, suite: str = ""):
        self.path, self.commit, self.wait, self.suite = path, commit, wait, suite
        self.guard = FileLock(path.with_name(path.name + LOCK_GUARD_SUFFIX))

    def __enter__(self):
        told = False
        while not self._take():
            pid, commit, _ = read_lock(self.path)
            # A holder that has not written the lock file yet has no pid to name
            holder = f" (pid {pid})" if pid and pid_alive(pid) else ""
            if not self.wait:
                raise RunError(f"another alltests run{holder} holds {self.path}")
            if not told:
                print(f"alltests: waiting for the run of {commit[:12] or 'another commit'}{holder} to end", flush=True)
                told = True
            pause(WAIT_POLL_S)
        return self

    def _take(self) -> bool:
        if not self.guard.try_acquire():
            return False
        written = False
        try:
            written = self._write()
        finally:
            if not written:
                self.guard.release()
        return written

    def _write(self) -> bool:
        pid = read_lock(self.path)[0]
        if pid and pid_alive(pid):
            return False
        self.path.unlink(missing_ok=True)
        try:
            handle = os.open(self.path, os.O_CREAT | os.O_EXCL | os.O_WRONLY)
        except FileExistsError:
            # A run that takes no guard came first
            return False
        with os.fdopen(handle, "w", encoding="utf-8") as stream:
            stream.write(f"{os.getpid()}\n{self.commit}\n" + (f"{self.suite}\n" if self.suite else ""))
        return True

    def __exit__(self, *exc):
        try:
            # A run that takes no guard may have replaced the file, and it is that run's then
            if read_lock(self.path)[0] == os.getpid():
                self.path.unlink(missing_ok=True)
        finally:
            self.guard.release()


def windows_pid_alive(pid: int) -> bool:
    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.OpenProcess.argtypes = [ctypes.c_uint32, ctypes.c_int, ctypes.c_uint32]
    kernel32.OpenProcess.restype = ctypes.c_void_p
    kernel32.GetExitCodeProcess.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_uint32)]
    kernel32.CloseHandle.argtypes = [ctypes.c_void_p]
    handle = kernel32.OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, False, pid)
    if not handle:
        return ctypes.get_last_error() == ERROR_ACCESS_DENIED
    try:
        code = ctypes.c_uint32()
        # A process that cannot be asked counts as alive: its lock is not to be taken over
        return not kernel32.GetExitCodeProcess(handle, ctypes.byref(code)) or code.value == STILL_ACTIVE
    finally:
        kernel32.CloseHandle(handle)


def pid_alive(pid: int) -> bool:
    # Signal 0 is CTRL_C_EVENT on Windows: os.kill(pid, 0) there is no question but a Ctrl+C
    if os.name == "nt":
        return windows_pid_alive(pid)
    try:
        os.kill(pid, 0)
    except ProcessLookupError:
        return False
    except PermissionError:
        return True
    return True


def suite_name(text: str) -> str:
    if not SUITE_NAME.fullmatch(text):
        raise argparse.ArgumentTypeError(f"'{text}' is not a suite name ({SUITE_NAME.pattern})")
    if text == FULL_RUN_PRESET:
        raise argparse.ArgumentTypeError(f"'{text}' is the full run: omit --suite")
    return text


def parse_args(argv: list[str] | None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="Run every test of a repository on a commit of its base branch and record the result.")
    parser.add_argument("--repo", type=Path, default=Path.cwd(), help="the repository to test (default: the current folder); an app names its root")
    parser.add_argument("--main-checkout", action="store_true", help="test from the main checkout of the repository --repo is a worktree of: a pipeline's worktree has no .venv and no .env")
    parser.add_argument("--base", default=DEFAULT_BASE, help=f"the local base branch whose tip is tested (default: {DEFAULT_BASE})")
    parser.add_argument("--commit", help="test this commit instead of the base tip (the deploy gate: the commit to deploy)")
    parser.add_argument("--preset", default=DEFAULT_PRESETS.get(platform.system()), help="the configure preset; the tests run with <preset>-all, or <preset>-<suite> (default: macos-debug on macOS)")
    parser.add_argument("--suite", type=suite_name, help="run the test preset <preset>-<suite> instead of every test; its result is recorded apart and passes no gate that asks for the full run")
    parser.add_argument("--area", default=DEFAULT_AREA, help=f"the todo area of the entries (default: {DEFAULT_AREA}; an app names its own)")
    parser.add_argument("--work-dir", type=Path, help=f"the worktree, build, logs and results folder (default: ~/.cache/bagi-alltests/<repository>, {results.HOME_VARIABLE} moves the parent)")
    parser.add_argument("--max-entries", type=int, default=DEFAULT_MAX_ENTRIES, help=f"more failing tests than this file one entry for all (default: {DEFAULT_MAX_ENTRIES})")
    parser.add_argument("--dry-run", action="store_true", help="run the build and the tests, but write nothing to the todo store or the results file")
    parser.add_argument("--wait", action="store_true", help="wait for a run that holds the work folder, and take the result it recorded for the commit instead of a second run")
    parser.add_argument("--show-output", action="store_true", help="print the output of the build and the tests too, not only into the log files (a pipeline: its page shows the log and the percent)")
    parser.add_argument("--cmake", default="cmake", help=argparse.SUPPRESS)
    parser.add_argument("--ctest", default="ctest", help=argparse.SUPPRESS)
    parser.add_argument("--todo", default=shlex.join([sys.executable, str(TODO_SCRIPT)]), help=argparse.SUPPRESS)
    args = parser.parse_args(argv)
    if not args.preset:
        parser.error(f"name --preset: no default on {platform.system()}")
    args.suite = args.suite or ""
    return args


def run(argv: list[str] | None = None, restart: list[str] | None = None) -> int:
    """`restart` runs this process again (alltests_host.leave_background_band); a caller in another program passes none, as that
    program would be replaced."""
    args = parse_args(argv)
    try:
        return run_checked(args, restart)
    except (RunError, GitError, OSError, ValueError) as error:
        print(f"alltests.py: {error}", file=sys.stderr)
        return EXIT_ERROR


def run_checked(args: argparse.Namespace, restart: list[str] | None = None) -> int:
    # First, so that a restart repeats nothing and every process of the run inherits the priority
    host.leave_background_band(restart)
    repo = Path(git(args.repo.resolve(), "rev-parse", "--show-toplevel")).resolve()
    if args.main_checkout:
        # The main worktree is always the first one listed
        repo = Path(git(repo, "worktree", "list", "--porcelain").splitlines()[0].removeprefix("worktree ")).resolve()
    revision = args.commit or f"refs/heads/{args.base}"
    try:
        commit = git(repo, "rev-parse", "--verify", "--quiet", f"{revision}^{{commit}}")
    except GitError:
        raise RunError(f"{repo} has no commit {args.commit or 'branch ' + args.base}") from None
    repo_name = results.repo_key(repo)
    work = (args.work_dir or results.home() / repo_name).resolve()
    results_file, logs = work / results.RESULTS_FILE_NAME, work / "logs"
    tools = Tools(split_command(args.cmake), split_command(args.ctest), split_command(args.todo))
    suite = args.suite
    drafts = logs / (f"{DRAFTS_FOLDER}-{suite}" if suite else DRAFTS_FOLDER)
    context = Context(repo, repo_name, commit, args.preset, args.base, args.area, tools, args.dry_run, drafts, suite)
    test_preset = ctest_preset(args.preset, suite)
    print(f"alltests: {repo_name} at {commit[:12]} ({args.commit or args.base}), preset {test_preset}, work folder {work}", flush=True)
    with host.keep_awake(), Lock(work / LOCK_FILE, commit, wait=args.wait, suite=suite):
        data = results.load(results_file, repo_name)
        recorded = results.answering(data, commit, suite)
        if args.wait and recorded:
            print(f"alltests: {recorded.get('status')} {commit[:12]} was recorded at {recorded.get('finished', '?')}: no second run", flush=True)
            return EXIT_GREEN if recorded.get("status") == results.GREEN else EXIT_RED
        update_worktree(repo, work / "worktree", commit)
        outcomes = {}
        for preset in run_presets(work / "worktree", args.preset, suite):
            # A folder of its own for another preset, whose run would otherwise delete the JUnit files of the main one
            folder = logs if preset == args.preset else logs / preset
            outcomes[preset] = build_and_test(tools, work / "worktree", preset, folder, suite, args.show_output)
        outcome = merge(outcomes)
        entries = file_entries(context, data, outcome, args.max_entries) if outcome.status == results.RED or outcome.flaky else []
        ledger = results.ledger(data, suite)
        forget_passing(ledger, outcome, args.max_entries)
        # A green full run proves every suite green
        if not suite and outcome.status == results.GREEN:
            for held in data.get("suites", {}).values():
                held["failing"].clear()
        ledger["results"][commit] = {
            "status": outcome.status, "preset": test_preset, "base": args.base, "finished": now(),
            "failed": outcome.failed, "flaky": outcome.flaky, "entries": entries, "tests": outcome.tests,
            "skipped": outcome.skipped,
            "skippedCases": {ctest_preset(preset, suite): run.skipped_cases for preset, run in outcome.outcomes.items()},
            "flakyWhy": {name: {ctest_preset(preset, suite): flake.reason for preset, flake in held.items()} for name, held in outcome.flakes.items()},
        }
        if suite:
            ledger["results"][commit]["suite"] = suite
        else:
            ledger["results"][commit]["presets"] = [ctest_preset(preset) for preset in outcome.outcomes]
            ledger["results"][commit]["failedIn"] = {name: [ctest_preset(preset) for preset in held] for name, held in outcome.failures.items()}
            if not profile_preset(work / "worktree"):
                ledger["results"][commit]["profile"] = results.NO_PROFILE
        if args.dry_run:
            print(f"dry run: {results_file} is not written", flush=True)
        else:
            results.save(results_file, data)
        # Read under the lock: the next run moves the worktree
        listed = work / "worktree" / parsers.EXPECTED_SKIPS
        expected = listed.read_text(encoding="utf-8", errors="replace") if listed.is_file() else ""
        skip_report = [line for preset, run in outcome.outcomes.items()
                       for line in parsers.skip_lines(ctest_preset(preset, suite), run.skipped_cases, parsers.expected_skips(expected, preset))]
    report(outcome, suite, commit, entries, results_file, logs)
    for line in skip_report:
        print(f"alltests: {line}", flush=True)
    return EXIT_GREEN if outcome.status == results.GREEN else EXIT_RED


def report(outcome: Merged, suite: str, commit: str, entries: list[str], results_file: Path, logs: Path) -> None:
    def named(name: str, presets) -> str:
        return f"{name} ({', '.join(ctest_preset(preset, suite) for preset in presets)})"

    ran = ", ".join(ctest_preset(preset, suite) for preset in outcome.outcomes)
    skipped = f", {len(outcome.skipped)} skipped" + (f": {', '.join(outcome.skipped)}" if outcome.skipped else "")
    if outcome.status == results.GREEN:
        print(f"alltests: green {commit[:12]} ({ran}), {outcome.tests} tests{skipped}", flush=True)
    else:
        failed = ", ".join(named(name, outcome.failures[name]) for name in outcome.failed)
        print(f"alltests: red {commit[:12]} ({ran}), {len(outcome.failed)} failed: {failed}{skipped}", flush=True)
    smoke = []
    for name, texts in outcome.failures.items():
        presets = [preset for preset, text in texts.items() if text.startswith(SMOKE_SKIPPED)]
        if presets:
            smoke.append(named(name, presets))
    if smoke:
        print(f"alltests: red because smoke tests were skipped (exit 77: no product or no Python): {', '.join(smoke)}", flush=True)
    if outcome.flaky:
        print(f"alltests: flaky (failed once, passed once): {', '.join(outcome.flaky)}", flush=True)
    if entries:
        print(f"alltests: entries: {', '.join(entries)}", flush=True)
    print(f"alltests: results {results_file}, logs {logs}", flush=True)


if __name__ == "__main__":
    sys.exit(run(restart=[sys.executable, *sys.orig_argv[1:]]))
