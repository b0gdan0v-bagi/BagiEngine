"""The full test run: every test of a repository (the ctest preset `<p>-all`, the `extended` checks included) on a commit of its
base branch, in a worktree and a build folder of its own, with the result kept per commit for the deploy gate.

    python3 tools/alltests/alltests.py                                   # the tip of the local main of this repository
    python3 tools/alltests/alltests.py --commit HEAD                      # the commit HEAD names (the deploy gate's hint)
    python3 tools/alltests/alltests.py --suite apk                        # a smaller set, the test preset <p>-apk, recorded apart
    python3 engine/tools/alltests/alltests.py --repo . --area mahjong     # a game, for itself
    python3 tools/alltests/alltests.py --dry-run                          # the same run; the store and the results file are not written

The steps, in order (each command is printed before it runs; its output goes to <work>/logs/):
  0. on macOS the run leaves the background band that a parent such as a launchd `Background` job puts it in (it may restart
     itself for that, with the same pid) and says its priority (alltests_host.py). From here until it ends, a wait for another
     run included, it holds off the idle sleep of the Mac;
  1. the worktree <work>/worktree of the repository, detached at the commit (made on the first run); every submodule that is
     initialised in the repository is cloned from that local copy, so nothing is fetched from a remote; the repository's .venv
     (and engine/.venv of a game) is linked into it, so the configure finds the Python of the reflection generator;
  2. cmake --preset <p>, cmake --build --preset <p> (every target), ctest --preset <p>-all (<p>-<suite> with --suite), and once
     more with --rerun-failed: a test that passes the second time is reported as flaky and is not a failure;
  3. the result of the commit goes to <work>/results.json (alltests_results.py), which the deploy scripts read; a suite's result
     is kept apart from the full run's and passes no gate that asks for the full run;
  4. each failure adds or updates the todo entry alltests-<test> (actor alltests): the range of commits since the last green run
     and the failure text. A failing build is alltests-build. An entry the store does not take (it cannot be used, or it refuses the
     write) is left as <work>/logs/entries/<id>.md (entries-<suite>/ in a suite run), and the result is recorded all the same. A green run calls no store.
<work> is ~/.cache/bagi-alltests/<repository> (BAGI_ALLTESTS_HOME moves the parent; --work-dir names another).
Exit code 0 green, 3 red, 1 an error (no result is recorded). Standard library only, Python 3.10+. Never fetches, pulls or pushes.
"""

import argparse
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

import alltests_host as host  # noqa: E402
import alltests_results as results  # noqa: E402
from alltests_results import GitError, git  # noqa: E402

TOOLS_DIR = Path(__file__).resolve().parents[1]
TODO_SCRIPT = TOOLS_DIR / "todo" / "todo.py"
ACTOR = "alltests"
ENTRY_PREFIX = "alltests-"
STORE_REFUSED_EXIT = 2  # todo.py: the store refused (no such entry, a stale version, no right)
STORE_TIMEOUT_S = 120  # a hung call must not hang the run; the first call of a checkout also downloads the served CLI
DRAFTS_FOLDER = "entries"  # in the logs folder
DEFAULT_BASE = "main"
DEFAULT_AREA = "engine"
DEFAULT_PRESETS = {"Darwin": "macos-debug", "Windows": "windows-clang-debug"}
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
# The states of a commit's tests the store shows beside its builds (BagiTodo's page Builds, `todo.py tests report`)
TESTS_RUNNING, TESTS_GREEN, TESTS_RED = "running", "green", "red"
LOCK_FILE = "alltests.lock"
# How often a run started with --wait looks whether the run ahead of it has ended
WAIT_POLL_S = 5.0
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


class Outcome(NamedTuple):
    status: str
    failed: list[str]
    flaky: list[str]
    tests: int
    texts: dict[str, str]
    skipped: list[str]


class Junit(NamedTuple):
    failed: list[str]
    tests: int
    texts: dict[str, str]
    skipped: list[str]
    # The skipped tests labelled `smoke`, with their output
    smoke_skipped: dict[str, str]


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


def entry_id(test: str) -> str:
    if test in SPECIAL_IDS:
        return ENTRY_PREFIX + SPECIAL_IDS[test]
    slug = re.sub(r"[^A-Za-z0-9_-]+", "-", test).strip("-") or "unnamed"
    name = ENTRY_PREFIX + slug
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
                    print(line.decode("utf-8", "replace"), end="", flush=True)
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
    parent is not in the worktree (a game whose engine/ is not initialised) is left out."""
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
            shutil.rmtree(target)
        if not (target / ".git").exists():
            if target.exists():
                shutil.rmtree(target)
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
    """The failed test names in the file's order, the count of tests, the output of each failed one, the skipped names and the
    skipped smoke tests with their output.

    Read with patterns rather than an XML parser: ctest writes a fixed form, and the parser needs pyexpat, which a Homebrew Python
    can lack (a library of the OS older than the one it was built against)."""
    if not path.is_file():
        raise RunError(f"ctest wrote no {path.name}: see the log beside it")
    cases = list(JUNIT_CASE.finditer(path.read_text(encoding="utf-8", errors="replace")))
    junit = Junit([], len(cases), {}, [], {})
    for match in cases:
        attributes = {key: html.unescape(value) for key, value in JUNIT_ATTRIBUTE.findall(match["attributes"])}
        content = match["content"] or ""
        name = attributes.get("name", "")
        output = JUNIT_OUTPUT.search(content)
        text = html.unescape(output[1]) if output else ""
        if attributes.get("status") == "fail" or "<failure" in content or "<error" in content:
            junit.failed.append(name)
            junit.texts[name] = text
        elif attributes.get("status") in JUNIT_NOT_RUN or "<skipped" in content:
            junit.skipped.append(name)
            labels = JUNIT_LABELS.search(content)
            if labels and SMOKE_LABEL in html.unescape(labels[1]).split(";"):
                junit.smoke_skipped[name] = text
    return junit


def build_and_test(tools: Tools, worktree: Path, preset: str, logs: Path, suite: str = "", show: bool = False) -> Outcome:
    for name in ("ctest.xml", "rerun.xml"):
        (logs / name).unlink(missing_ok=True)
    for step, command in (("configure", [*tools.cmake, "--preset", preset]), ("build", [*tools.cmake, "--build", "--preset", preset])):
        if run_logged(command, worktree, logs / f"{step}.log", show):
            text = (logs / f"{step}.log").read_text(encoding="utf-8", errors="replace")
            return Outcome(results.RED, [BUILD_FAILURE], [], 0, {BUILD_FAILURE: f"$ {shlex.join(command)}\n{tail(text)}"}, [])
    test_preset = ctest_preset(preset, suite)
    code = run_logged([*tools.ctest, "--preset", test_preset, "--output-junit", str(logs / "ctest.xml")], worktree, logs / "ctest.log", show)
    first = read_junit(logs / "ctest.xml")
    # A suite is a filter a repository writes: one that matches nothing would be a green that tested nothing
    if suite and not first.tests:
        raise RunError(f"the test preset {test_preset} ran no test: see its filter and {logs / 'ctest.log'}")
    if code and not first.failed:
        raise RunError(f"ctest failed with exit code {code} and no failed test: {tail((logs / 'ctest.log').read_text(errors='replace'), 10)}")
    # A skipped smoke test is a failure of its own: it is not run again, as nothing on the machine changes between the two runs
    smoke = {name: f"{SMOKE_SKIPPED}\n{text}" for name, text in first.smoke_skipped.items()}
    if not first.failed:
        return Outcome(results.RED if smoke else results.GREEN, list(smoke), [], first.tests, smoke, first.skipped)
    # Once more alone: a case that is only slow under the load of a full run passes here, and the second output is the one filed
    run_logged([*tools.ctest, "--preset", test_preset, "--rerun-failed", "--output-junit", str(logs / "rerun.xml")], worktree, logs / "rerun.log", show)
    again = read_junit(logs / "rerun.xml")
    still = [name for name in first.failed if name in again.failed] + list(smoke)
    flaky = [name for name in first.failed if name not in again.failed]
    return Outcome(results.RED if still else results.GREEN, still, flaky, first.tests, {**again.texts, **smoke}, first.skipped)


# --- The todo entries ----------------------------------------------------------------------------------------------------------


def last_green(repo: Path, data: dict, commit: str, suite: str = "") -> str | None:
    """The newest green commit that is an ancestor of `commit`: of the full runs, and for a suite of its own runs too."""
    ledgers = [data, results.ledger(data, suite)] if suite else [data]
    greens = sorted(((r.get("finished", ""), sha) for held in ledgers for sha, r in held["results"].items()
                     if r.get("status") == results.GREEN and sha != commit), reverse=True)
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


def entry_text(context: Context, test: str, since: str, text: str, range_text: str, names: list[str]) -> tuple[str, str]:
    short, test_preset = context.commit[:12], ctest_preset(context.preset, context.suite)
    run_words = f"the `{context.suite}` suite run" if context.suite else "the full test run"
    if test == BUILD_FAILURE:
        title = f"alltests: the build of {context.preset} fails"
        wrong = f"the build of `{context.preset}` (configure or build) fails in {run_words} of `{context.repo_name}` at `{short}`."
        again = f"- Reproduce: `cmake --preset {context.preset} && cmake --build --preset {context.preset}` on that commit."
    elif test == MANY_FAILURES:
        title = f"alltests: {len(names)} tests fail"
        listed = ", ".join(f"`{name}`" for name in names[:MANY_NAMES_LISTED])
        wrong = f"{len(names)} tests fail in {run_words} (`{test_preset}`) of `{context.repo_name}` at `{short}`: {listed}."
        again = f"- Reproduce: `ctest --preset {test_preset}` on that commit; so many failures are usually one cause."
    else:
        title = f"alltests: {test} fails"
        wrong = f"`{test}` fails twice in a row in {run_words} (`{test_preset}`) of `{context.repo_name}` at `{short}`."
        again = f"- Reproduce: `ctest --preset {test_preset} -R '^{re.escape(test)}$' --output-on-failure` on that commit."
    body = "\n".join([
        f"**What is wrong:** {wrong}",
        "",
        f"- First seen failing at `{since[:12]}`; last at `{short}` ({now()}, base `{context.base}`).",
        range_text,
        again,
        "- Filed by `alltests` (`tools/alltests/CLAUDE.md`): the next failure of the same test updates this entry; a green run does not close it.",
        "",
        f"**Failure text** (the last {FAILURE_TEXT_LINES} lines of the second run):",
        "",
        fenced(tail(text) or "(no output)"),
        "",
    ])
    return title, body


def last_line(done: subprocess.CompletedProcess) -> str:
    """The last line the CLI printed: its loader may put a warning before the error."""
    lines = (done.stderr.strip() or done.stdout.strip()).splitlines()
    return lines[-1] if lines else f"exit code {done.returncode}"


def todo(context: Context, *args: str, body: str | None = None) -> subprocess.CompletedProcess:
    """One call of the todo CLI, which ends with 0 or with the store's refusal; anything else raises StoreUnavailable."""
    command = [*context.tools.todo, "--actor", ACTOR, *args]
    try:
        done = subprocess.run(command, cwd=context.repo, input=body, capture_output=True, text=True, check=False, timeout=STORE_TIMEOUT_S)
    except subprocess.TimeoutExpired:
        raise StoreUnavailable(f"the todo CLI gave no answer within {STORE_TIMEOUT_S} s") from None
    except (OSError, ValueError) as error:
        raise StoreUnavailable(f"the todo CLI cannot be run: {error}") from None
    if done.returncode not in (0, STORE_REFUSED_EXIT):
        raise StoreUnavailable(last_line(done))
    return done


def file_entry(context: Context, test: str, title: str, body: str) -> str:
    """Adds the entry, or updates the one of an earlier failure (reopened when it was closed). Returns what was done."""
    entry = entry_id(test)
    shown = todo(context, "show", entry, "--json")
    if shown.returncode == STORE_REFUSED_EXIT:
        args = ["add", entry, "--area", context.area, "--title", title, "--body-file", "-"]
        done = "filed"
    else:
        try:
            data = json.loads(shown.stdout)
        except ValueError:
            raise StoreUnavailable(f"todo show {entry} printed no JSON: {last_line(shown)}") from None
        data = data.get("entry", data)
        args = ["edit", entry, "--body-file", "-"]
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


def tests_detail(record: dict, suite: str = "") -> str:
    """The one line the store shows with a commit's result: the count of a green run, the names a red one failed on. A commit has
    one state for every suite, so the line names the suite of a suite's record; `suite` names the one a full record answers for."""
    if record.get("status") == results.GREEN:
        detail = f"{record.get('tests', 0)} tests"
    else:
        detail = "failed: " + ", ".join(record.get("failed") or ["?"])
    if record.get("suite"):
        return f"{record['suite']} suite: {detail}"
    return f"{suite} suite: full run, {detail}" if suite else detail


class Reported(NamedTuple):
    why: str = ""  # "" when the store took the report
    refused: bool = False  # the CLI ran and said no (exit 2: an older CLI without `tests`, a store not deployed yet): it can still file


def report_tests(repo: Path, todo_command: list[str], commit: str, state: str, detail: str = "") -> Reported:
    """Tell the store the state of the tests of `commit`. Never raises: the page that shows it is a view, so a missing store, token or
    an older CLI without `tests` costs the badge only."""
    detail = " ".join(detail.split())  # one line: an error can carry the tail of a log
    args = ["--actor", ACTOR, "tests", "report", commit, "--state", state, *(["--detail", detail] if detail else [])]
    try:
        done = subprocess.run([*todo_command, *args], cwd=repo, capture_output=True, text=True, check=False, timeout=STORE_TIMEOUT_S)
    except subprocess.TimeoutExpired:
        return Reported(f"the todo CLI gave no answer within {STORE_TIMEOUT_S} s")
    except (OSError, ValueError) as error:
        return Reported(f"the todo CLI cannot be run: {error}")
    if done.returncode == 0:
        return Reported()
    return Reported(last_line(done), done.returncode == STORE_REFUSED_EXIT)


def report_state(context: Context, state: str, detail: str = "") -> Reported:
    """report_tests for the run's commit, with its line in the log."""
    if context.dry_run:
        print(f"would run: todo --actor {ACTOR} tests report {context.commit[:12]} --state {state}", flush=True)
        return Reported()
    reported = report_tests(context.repo, list(context.tools.todo), context.commit, state, detail)
    if reported.why:
        print(f"alltests: the tests state '{state}' was not reported to the store: {reported.why}", flush=True)
    return reported


def write_draft(folder: Path, entry: str, title: str, body: str) -> None:
    folder.mkdir(parents=True, exist_ok=True)
    (folder / f"{entry}.md").write_text(f"# {title}\n\n{body}", encoding="utf-8")


def file_entries(context: Context, data: dict, outcome: Outcome, max_entries: int, unavailable: str = "") -> list[str]:
    """Files the failures of the run and marks them failing in the run's ledger of `data`; returns one line per entry.

    The store never ends the run: an entry it does not take becomes a draft, and once it cannot be used (`unavailable`: the report of
    the run's start already found so) it is not asked again."""
    failing = results.ledger(data, context.suite)["failing"]
    failed = outcome.failed
    if len(failed) > max_entries:
        failed = [MANY_FAILURES]
    green = last_green(context.repo, data, context.commit, context.suite)
    range_text = commit_range(context.repo, green, context.commit)
    shutil.rmtree(context.drafts, ignore_errors=True)
    done, drafted = [], []
    refusal = ""
    for test in failed:
        since = failing.get(test, {}).get("since", context.commit)
        text = outcome.texts.get(test, "\n".join(outcome.failed) if test == MANY_FAILURES else "")
        title, body = entry_text(context, test, since, text, range_text, outcome.failed)
        entry = entry_id(test)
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
        failing[test] = {"since": since, "entry": entry}
    if drafted:
        why = f"the todo store cannot be used: {unavailable}" if unavailable else f"the todo store refused: {refusal}"
        print(f"alltests: not filed: {', '.join(drafted)} ({why}); drafts in {context.drafts}, file them with /todo-add", flush=True)
    return done


def forget_passing(ledger: dict, outcome: Outcome, max_entries: int) -> None:
    """Only what failed in this run stays failing (its first failure is kept for the entry); after a broken build nothing is known
    about the tests, so they keep theirs."""
    if outcome.failed == [BUILD_FAILURE]:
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
    second run waits for the first to end instead of failing (an APK build's run in the background and Publish meet here)."""

    def __init__(self, path: Path, commit: str = "", wait: bool = False, *, suite: str = ""):
        self.path, self.commit, self.wait, self.suite = path, commit, wait, suite

    def __enter__(self):
        self.path.parent.mkdir(parents=True, exist_ok=True)
        told = False
        while True:
            pid, commit, _ = read_lock(self.path)
            if pid and pid_alive(pid):
                if not self.wait:
                    raise RunError(f"another alltests run (pid {pid}) holds {self.path}")
                if not told:
                    print(f"alltests: waiting for the run of {commit[:12] or 'another commit'} (pid {pid}) to end", flush=True)
                    told = True
                pause(WAIT_POLL_S)
                continue
            self.path.unlink(missing_ok=True)
            try:
                handle = os.open(self.path, os.O_CREAT | os.O_EXCL | os.O_WRONLY)
            except FileExistsError:
                # Another waiter took the stale lock between the read and the open
                if not self.wait:
                    raise RunError(f"another alltests run holds {self.path}") from None
                continue
            with os.fdopen(handle, "w") as stream:
                stream.write(f"{os.getpid()}\n{self.commit}\n" + (f"{self.suite}\n" if self.suite else ""))
            return self

    def __exit__(self, *exc):
        self.path.unlink(missing_ok=True)


def pid_alive(pid: int) -> bool:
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
    parser.add_argument("--repo", type=Path, default=Path.cwd(), help="the repository to test (default: the current folder); a game names its root")
    parser.add_argument("--main-checkout", action="store_true", help="test from the main checkout of the repository --repo is a worktree of: a pipeline's worktree has no .venv and no .env")
    parser.add_argument("--base", default=DEFAULT_BASE, help=f"the local base branch whose tip is tested (default: {DEFAULT_BASE})")
    parser.add_argument("--commit", help="test this commit instead of the base tip (the deploy gate: the commit to deploy)")
    parser.add_argument("--preset", default=DEFAULT_PRESETS.get(platform.system()), help="the configure preset; the tests run with <preset>-all, or <preset>-<suite> (default: macos-debug on macOS)")
    parser.add_argument("--suite", type=suite_name, help="run the test preset <preset>-<suite> instead of every test; its result is recorded apart and passes no gate that asks for the full run")
    parser.add_argument("--area", default=DEFAULT_AREA, help=f"the todo area of the entries (default: {DEFAULT_AREA}; a game names its own)")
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
            green = recorded.get("status") == results.GREEN
            report_state(context, TESTS_GREEN if green else TESTS_RED, tests_detail(recorded, suite))
            return EXIT_GREEN if green else EXIT_RED
        # A store that cannot be used, or does not take the reports, is not asked again for them (each call may wait STORE_TIMEOUT_S);
        # one that only refused the report still files the entries
        started = report_state(context, TESTS_RUNNING, f"{suite} suite" if suite else "")
        unavailable = "" if started.refused else started.why
        try:
            update_worktree(repo, work / "worktree", commit)
            outcome = build_and_test(tools, work / "worktree", args.preset, logs, suite, args.show_output)
        except (RunError, GitError, OSError) as error:
            # Else the page would show the commit's tests running for ever; nothing is recorded, so a red here names the error,
            # except over a green full run, which a suite that could not run does not take back
            if not started.why:
                full = results.answering(data, commit)
                if suite and full and full.get("status") == results.GREEN:
                    report_state(context, TESTS_GREEN, tests_detail(full, suite))
                else:
                    report_state(context, TESTS_RED, f"{suite + ' suite: ' if suite else ''}alltests error: {error}")
            raise
        entries = file_entries(context, data, outcome, args.max_entries, unavailable) if outcome.status == results.RED else []
        ledger = results.ledger(data, suite)
        forget_passing(ledger, outcome, args.max_entries)
        # A green full run proves every suite green
        if not suite and outcome.status == results.GREEN:
            for held in data.get("suites", {}).values():
                held["failing"].clear()
        ledger["results"][commit] = {
            "status": outcome.status, "preset": test_preset, "base": args.base, "finished": now(),
            "failed": outcome.failed, "flaky": outcome.flaky, "entries": entries, "tests": outcome.tests,
            "skipped": outcome.skipped, **({"suite": suite} if suite else {}),
        }
        if args.dry_run:
            print(f"dry run: {results_file} is not written", flush=True)
        else:
            results.save(results_file, data)
        if not started.why:
            answer = results.answering(data, commit, suite)
            report_state(context, answer["status"], tests_detail(answer, suite))
    report(outcome, commit, entries, results_file, logs)
    return EXIT_GREEN if outcome.status == results.GREEN else EXIT_RED


def report(outcome: Outcome, commit: str, entries: list[str], results_file: Path, logs: Path) -> None:
    skipped = f", {len(outcome.skipped)} skipped" + (f": {', '.join(outcome.skipped)}" if outcome.skipped else "")
    if outcome.status == results.GREEN:
        print(f"alltests: green {commit[:12]}, {outcome.tests} tests{skipped}", flush=True)
    else:
        print(f"alltests: red {commit[:12]}, {len(outcome.failed)} failed: {', '.join(outcome.failed)}{skipped}", flush=True)
    smoke = [name for name in outcome.failed if outcome.texts.get(name, "").startswith(SMOKE_SKIPPED)]
    if smoke:
        print(f"alltests: red because smoke tests were skipped (exit 77: no product or no Python): {', '.join(smoke)}", flush=True)
    if outcome.flaky:
        print(f"alltests: flaky (failed once, passed alone): {', '.join(outcome.flaky)}", flush=True)
    if entries:
        print(f"alltests: entries: {', '.join(entries)}", flush=True)
    print(f"alltests: results {results_file}, logs {logs}", flush=True)


if __name__ == "__main__":
    sys.exit(run(restart=[sys.executable, *sys.orig_argv[1:]]))
