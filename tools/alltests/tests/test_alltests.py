"""alltests.py over a real repository made in a temp folder, with fake cmake, ctest and todo CLI (tests/fakes.py): no build, no
store, no network. Run: .venv/bin/python -m pytest tools/alltests/tests"""

import contextlib
import functools
import html
import importlib.util
import json
import os
import stat
import platform
import shlex
import subprocess
import sys
from pathlib import Path
from types import SimpleNamespace

import pytest

TESTS_DIR = Path(__file__).resolve().parent
sys.path.insert(0, str(TESTS_DIR.parent))

import alltests  # noqa: E402
import alltests_results  # noqa: E402

FAKES = TESTS_DIR / "fakes.py"
STRESS_SMOKE = TESTS_DIR.parents[1] / "stress" / "tests" / "stress_smoke.py"
TESTS = "Core.Adds,Core.Sorts,Scene/Param.Case/0,BagiStressControlSmoke"
BOTH = ["macos-debug-all", "macos-profile-all"]
# The tables of the script: `isolated` replaces them with ones of this machine
REAL_DEFAULT_PRESETS, REAL_PROFILE_PRESETS = alltests.DEFAULT_PRESETS, alltests.PROFILE_PRESETS
CASE_A, CASE_B = "BagiEngineTests:Core.A", "BagiEngineTests:Core.B"
ENTRY_A = "alltests-BagiEngineTests-Core-A"


@pytest.fixture(autouse=True)
def isolated(monkeypatch, tmp_path):
    empty = tmp_path / "empty.gitconfig"
    empty.write_text("", encoding="utf-8")
    monkeypatch.setenv("GIT_CONFIG_GLOBAL", str(empty))
    monkeypatch.setenv("GIT_CONFIG_SYSTEM", str(empty))
    for who in ("AUTHOR", "COMMITTER"):
        monkeypatch.setenv(f"GIT_{who}_NAME", "Tester")
        monkeypatch.setenv(f"GIT_{who}_EMAIL", "tester@example.com")
    monkeypatch.setenv("FAKE_CALLS", str(tmp_path / "calls.jsonl"))
    monkeypatch.setenv("FAKE_STORE", str(tmp_path / "store.json"))
    monkeypatch.setenv("FAKE_TESTS", TESTS)
    monkeypatch.setenv("FAKE_SMOKE", "BagiStressControlSmoke")
    for name in ("FAKE_FAILING", "FAKE_FLAKY", "FAKE_LATE", "FAKE_CRASH", "FAKE_TIMEOUT", "FAKE_CASES", "FAKE_FAIL_STEP", "FAKE_SKIPPED", "FAKE_SKIPPED_AGAIN",
                 "FAKE_TODO_DOWN", "FAKE_TODO_REFUSED"):
        monkeypatch.delenv(name, raising=False)
    # A run in this process must change neither the priority of pytest nor the sleep of the machine
    monkeypatch.setattr(alltests.host, "leave_background_band", lambda restart=None: None)
    monkeypatch.setattr(alltests.host, "keep_awake", contextlib.nullcontext)
    monkeypatch.setattr(alltests, "DEFAULT_PRESETS", {platform.system(): "macos-debug"})
    monkeypatch.setattr(alltests, "PROFILE_PRESETS", {platform.system(): "macos-profile"})


def git(repo: Path, *args: str) -> str:
    return subprocess.run(["git", "-C", str(repo), *args], capture_output=True, text=True, check=True).stdout.strip()


def commit(repo: Path, name: str) -> str:
    (repo / f"{name}.txt").write_text(name, encoding="utf-8")
    git(repo, "add", f"{name}.txt")
    git(repo, "commit", "-q", "-m", name)
    return git(repo, "rev-parse", "HEAD")


class Rig:
    def __init__(self, tmp_path: Path):
        self.tmp = tmp_path
        self.repo = tmp_path / "Game"
        self.work = tmp_path / "cache" / "Game"
        self.repo.mkdir()
        git(self.repo, "init", "-q", "-b", "main")
        (self.repo / alltests.PRESETS_FILE).write_text(json.dumps({"testPresets": [{"name": "macos-profile-all"}]}), encoding="utf-8")
        git(self.repo, "add", alltests.PRESETS_FILE)
        self.first = commit(self.repo, "first")

    def run(self, *argv: str, fake_todo: bool = True) -> int:
        fake = f"{sys.executable} {FAKES}"
        todo = ["--todo", f"{fake} todo"] if fake_todo else []
        return alltests.run(["--repo", str(self.repo), "--work-dir", str(self.work), "--preset", "macos-debug",
                             "--cmake", f"{fake} cmake", "--ctest", f"{fake} ctest", *todo, *argv])

    def drafts(self, name: str = alltests.DRAFTS_FOLDER) -> list[str]:
        folder = self.work / "logs" / name
        return sorted(path.name for path in folder.iterdir()) if folder.is_dir() else []

    def calls(self, tool: str) -> list[list[str]]:
        path = self.tmp / "calls.jsonl"
        lines = path.read_text(encoding="utf-8").splitlines() if path.is_file() else []
        return [call[1:] for call in map(json.loads, lines) if call[0] == tool]

    def store(self) -> dict:
        path = self.tmp / "store.json"
        return json.loads(path.read_text(encoding="utf-8")) if path.is_file() else {}

    def results(self) -> dict:
        return alltests_results.load(self.work / alltests_results.RESULTS_FILE_NAME)


@pytest.fixture
def rig(tmp_path):
    return Rig(tmp_path)


def test_a_green_run_builds_tests_with_the_all_preset_and_records_the_commit(rig, capsys):
    assert rig.run() == alltests.EXIT_GREEN
    worktree = str(rig.work / "worktree")
    assert [call[1:] for call in rig.calls("cmake")] == [["--preset", "macos-debug"], ["--build", "--preset", "macos-debug"],
                                                         ["--preset", "macos-profile"], ["--build", "--preset", "macos-profile"]]
    assert all(call[0] == worktree for call in rig.calls("cmake") + rig.calls("ctest"))
    assert [call[1:3] for call in rig.calls("ctest")] == [["--preset", preset] for preset in BOTH]
    result = rig.results()["results"][rig.first]
    assert (result["status"], result["preset"], result["presets"], result["failed"], result["failedIn"], result["tests"]) == \
        ("green", "macos-debug-all", BOTH, [], {}, 8)
    assert rig.calls("todo") == []
    assert f"alltests: green {rig.first[:12]} (macos-debug-all, macos-profile-all), 8 tests" in capsys.readouterr().out


def test_a_failure_of_the_profile_preset_only_is_red_and_filed_with_the_preset_named(rig, monkeypatch, capsys):
    monkeypatch.setenv("FAKE_FAILING", "Core.Sorts@macos-profile-all")
    assert rig.run() == alltests.EXIT_RED
    data = rig.results()
    result = data["results"][rig.first]
    assert (result["status"], result["failed"], result["failedIn"]) == ("red", ["Core.Sorts"], {"Core.Sorts": ["macos-profile-all"]})
    assert list(data["failing"]) == ["Core.Sorts"]
    body = rig.store()["alltests-Core-Sorts"]["body"]
    assert "in the full test run (`macos-profile-all`)" in body and "It does not fail with `macos-debug-all`." in body
    assert "`cmake --preset macos-profile && cmake --build --preset macos-profile && ctest --preset macos-profile-all -R" in body
    assert "ctest --preset macos-debug-all" not in body
    assert "1 failed: Core.Sorts (macos-profile-all)" in capsys.readouterr().out
    # The second run leaves the JUnit files of the first
    for folder in (rig.work / "logs", rig.work / "logs" / "macos-profile"):
        assert (folder / "ctest.xml").is_file()


def test_each_failing_preset_has_its_own_failure_text(rig, monkeypatch):
    monkeypatch.setenv("FAKE_FAILING", "Core.Sorts")
    assert rig.run() == alltests.EXIT_RED
    body = rig.store()["alltests-Core-Sorts"]["body"]
    assert body.count("(rerun)") == 2 and "`macos-debug-all`:" in body and "`macos-profile-all`:" in body
    assert "It does not fail with" not in body


def test_a_test_that_is_flaky_in_one_preset_and_fails_in_the_other_is_failed(rig, monkeypatch):
    monkeypatch.setenv("FAKE_FLAKY", "Core.Sorts@macos-debug-all")
    monkeypatch.setenv("FAKE_FAILING", "Core.Sorts@macos-profile-all")
    assert rig.run() == alltests.EXIT_RED
    result = rig.results()["results"][rig.first]
    assert (result["failed"], result["flaky"]) == (["Core.Sorts"], [])


def test_a_broken_profile_build_keeps_the_earlier_failing_tests_and_files_one_build_entry(rig, monkeypatch):
    monkeypatch.setenv("FAKE_FAILING", "Core.Adds")
    rig.run()
    second = commit(rig.repo, "second")
    monkeypatch.delenv("FAKE_FAILING")
    monkeypatch.setenv("FAKE_FAIL_STEP", "build@macos-profile")
    assert rig.run() == alltests.EXIT_RED
    data = rig.results()
    assert sorted(data["failing"]) == ["<build>", "Core.Adds"]
    assert data["results"][second]["failedIn"] == {"<build>": ["macos-profile-all"]}
    assert sorted(rig.store()) == ["alltests-Core-Adds", "alltests-build"]
    entry = rig.store()["alltests-build"]
    assert entry["title"] == "alltests: the build of macos-profile fails"
    assert "`cmake --preset macos-profile && cmake --build --preset macos-profile`" in entry["body"]
    assert "cmake --preset macos-debug" not in entry["body"]


def test_a_full_run_of_the_profile_preset_alone_does_not_pass_the_gate(rig, monkeypatch):
    monkeypatch.setenv("FAKE_FAILING", "Core.Sorts@macos-debug-all")
    rig.run("--preset", "macos-profile")
    verdict = alltests_results.check(rig.repo, rig.work / alltests_results.RESULTS_FILE_NAME)
    assert not verdict.green and "failed: Core.Sorts" in verdict.message
    result = rig.results()["results"][rig.first]
    assert (result["preset"], result["presets"]) == ("macos-profile-all", ["macos-profile-all", "macos-debug-all"])


@pytest.mark.parametrize("variable, value, said", [
    ("FAKE_TESTS", f"{TESTS},Editor.Only@macos-debug-all", "It was not run with `macos-profile-all`."),
    ("FAKE_SKIPPED", "Editor.Only@macos-profile-all", "It was not run with `macos-profile-all`."),
    ("FAKE_FLAKY", "Editor.Only@macos-profile-all", "It is flaky with `macos-profile-all`."),
])
def test_the_entry_says_a_preset_passed_a_test_only_when_it_ran_and_passed_it(rig, monkeypatch, variable, value, said):
    if variable != "FAKE_TESTS":
        monkeypatch.setenv("FAKE_TESTS", f"{TESTS},Editor.Only")
    monkeypatch.setenv("FAKE_FAILING", "Editor.Only@macos-debug-all")
    monkeypatch.setenv(variable, value)
    assert rig.run() == alltests.EXIT_RED
    body = rig.store()["alltests-Editor-Only"]["body"]
    assert said in body and "It does not fail with" not in body


@pytest.mark.parametrize("presets", [None, {"testPresets": [{"name": "macos-profile-all", "hidden": True}]}])
def test_the_commit_says_whether_the_full_run_has_a_profile_preset(rig, presets):
    file = rig.repo / alltests.PRESETS_FILE
    if presets is None:
        file.unlink()
    else:
        file.write_text(json.dumps(presets), encoding="utf-8")
    git(rig.repo, "commit", "-q", "-a", "-m", "no profile")
    tip = git(rig.repo, "rev-parse", "HEAD")
    assert rig.run() == alltests.EXIT_GREEN
    record = rig.results()["results"][tip]
    assert (record["presets"], record["profile"]) == (["macos-debug-all"], "none")
    assert alltests_results.check(rig.repo, rig.work / alltests_results.RESULTS_FILE_NAME).green
    # The commit that is tested counts, not the checkout
    assert rig.run("--commit", rig.first) == alltests.EXIT_GREEN
    record = rig.results()["results"][rig.first]
    assert record["presets"] == BOTH and "profile" not in record


def test_a_full_run_on_windows_runs_the_profile_preset_too(rig, monkeypatch):
    monkeypatch.setattr(alltests, "DEFAULT_PRESETS", REAL_DEFAULT_PRESETS)
    monkeypatch.setattr(alltests, "PROFILE_PRESETS", REAL_PROFILE_PRESETS)
    monkeypatch.setattr(alltests.platform, "system", lambda: "Windows")
    declared = {"testPresets": [{"name": "windows-clang-debug-all"}, {"name": "windows-clang-profile-editor-all"}]}
    (rig.repo / alltests.PRESETS_FILE).write_text(json.dumps(declared), encoding="utf-8")
    git(rig.repo, "commit", "-q", "-a", "-m", "windows presets")
    fake = f"{sys.executable} {FAKES}"
    assert alltests.run(["--repo", str(rig.repo), "--work-dir", str(rig.work), "--cmake", f"{fake} cmake", "--ctest", f"{fake} ctest",
                         "--todo", f"{fake} todo"]) == alltests.EXIT_GREEN
    record = rig.results()["results"][git(rig.repo, "rev-parse", "HEAD")]
    assert record["presets"] == ["windows-clang-debug-all", "windows-clang-profile-editor-all"] and "profile" not in record


def test_a_full_run_on_macos_runs_the_profile_preset_with_the_editor(rig, monkeypatch):
    monkeypatch.setattr(alltests, "PROFILE_PRESETS", REAL_PROFILE_PRESETS)
    monkeypatch.setattr(alltests.platform, "system", lambda: "Darwin")
    monkeypatch.setattr(alltests, "DEFAULT_PRESETS", REAL_DEFAULT_PRESETS)
    declared = {"testPresets": [{"name": "macos-debug-all"}, {"name": "macos-profile-editor-all"}]}
    (rig.repo / alltests.PRESETS_FILE).write_text(json.dumps(declared), encoding="utf-8")
    git(rig.repo, "commit", "-q", "-a", "-m", "mac presets")
    assert rig.run() == alltests.EXIT_GREEN
    record = rig.results()["results"][git(rig.repo, "rev-parse", "HEAD")]
    assert record["presets"] == ["macos-debug-all", "macos-profile-editor-all"] and "profile" not in record


def test_the_run_leaves_the_background_band_before_its_first_build_step(rig, monkeypatch):
    seen = []
    monkeypatch.setattr(alltests.host, "leave_background_band", lambda restart=None: seen.append((restart, rig.calls("cmake"))))
    assert rig.run() == alltests.EXIT_GREEN
    # Once, with no command to run again: a run called inside another program must not replace it
    assert seen == [(None, [])]
    assert rig.calls("cmake")


@pytest.mark.parametrize("failing, code", [("", alltests.EXIT_GREEN), ("Core.Sorts", alltests.EXIT_RED)])
def test_the_mac_is_kept_awake_from_before_the_lock_until_after_it(rig, monkeypatch, failing, code):
    monkeypatch.setenv("FAKE_FAILING", failing)
    lock = rig.work / alltests.LOCK_FILE
    events = []

    @contextlib.contextmanager
    def awake():
        events.append(("awake", lock.exists()))
        try:
            yield
        finally:
            events.append(("released", lock.exists()))

    def build_and_test(*args, build=alltests.build_and_test):
        events.append(("build", lock.exists()))
        return build(*args)

    monkeypatch.setattr(alltests.host, "keep_awake", awake)
    monkeypatch.setattr(alltests, "build_and_test", build_and_test)
    assert rig.run() == code
    assert events == [("awake", False), ("build", True), ("build", True), ("released", False)]


def test_the_worktree_is_detached_so_the_base_branch_stays_free_and_follows_the_local_tip(rig):
    rig.run()
    worktree = rig.work / "worktree"
    assert git(worktree, "rev-parse", "HEAD") == rig.first
    with pytest.raises(subprocess.CalledProcessError):
        git(worktree, "symbolic-ref", "-q", "HEAD")
    second = commit(rig.repo, "second")
    rig.run()
    assert git(worktree, "rev-parse", "HEAD") == second
    assert set(rig.results()["results"]) == {rig.first, second}


def test_commit_tests_the_named_commit_instead_of_the_base_tip(rig):
    commit(rig.repo, "second")
    assert rig.run("--commit", rig.first) == alltests.EXIT_GREEN
    assert git(rig.work / "worktree", "rev-parse", "HEAD") == rig.first
    assert list(rig.results()["results"]) == [rig.first]


def test_a_failure_files_one_entry_with_the_range_since_the_last_green_and_the_failure_text(rig, monkeypatch, capsys):
    rig.run()
    second = commit(rig.repo, "second")
    monkeypatch.setenv("FAKE_FAILING", "Scene/Param.Case/0")
    assert rig.run() == alltests.EXIT_RED
    entry = rig.store()["alltests-Scene-Param-Case-0"]
    assert (entry["area"], entry["status"], entry["title"]) == ("engine", "open", "alltests: Scene/Param.Case/0 fails")
    assert f"`{rig.first[:12]}..{second[:12]}`, 1" in entry["body"]
    assert "second" in entry["body"] and "(rerun)" in entry["body"]
    assert ["--actor", "alltests", "add", "alltests-Scene-Param-Case-0"] == rig.calls("todo")[-1][1:5]
    result = rig.results()["results"][second]
    assert (result["status"], result["failed"]) == ("red", ["Scene/Param.Case/0"])
    assert "alltests-Scene-Param-Case-0 (filed)" in capsys.readouterr().out


def test_a_second_failure_of_the_same_test_updates_the_open_entry(rig, monkeypatch):
    monkeypatch.setenv("FAKE_FAILING", "Core.Sorts")
    rig.run()
    second = commit(rig.repo, "second")
    rig.run()
    assert list(rig.store()) == ["alltests-Core-Sorts"]
    entry = rig.store()["alltests-Core-Sorts"]
    assert entry["version"] == 2
    assert f"First seen failing at `{rig.first[:12]}`; last at `{second[:12]}`" in entry["body"]
    edit = rig.calls("todo")[-1][1:]
    assert edit[:4] == ["--actor", "alltests", "edit", "alltests-Core-Sorts"] and "--expected-version" in edit


def test_a_closed_entry_of_the_same_test_is_reopened(rig, monkeypatch):
    monkeypatch.setenv("FAKE_FAILING", "Core.Sorts")
    rig.run()
    store = rig.store()
    store["alltests-Core-Sorts"]["status"] = "closed"
    (rig.tmp / "store.json").write_text(json.dumps(store), encoding="utf-8")
    commit(rig.repo, "second")
    rig.run()
    assert rig.store()["alltests-Core-Sorts"]["status"] == "open"


def test_a_test_that_passes_alone_is_flaky_filed_and_named_by_the_gate(rig, monkeypatch, capsys):
    monkeypatch.setenv("FAKE_FLAKY", "BagiStressControlSmoke")
    assert rig.run() == alltests.EXIT_GREEN
    data = rig.results()
    result = data["results"][rig.first]
    assert (result["status"], result["failed"], result["flaky"], data["failing"]) == ("green", [], ["BagiStressControlSmoke"], {})
    assert result["flakyWhy"] == {"BagiStressControlSmoke": dict.fromkeys(BOTH, "Failed")}
    assert result["entries"] == ["alltests-BagiStressControlSmoke (filed)"]
    rerun = rig.calls("ctest")[1]
    assert "--rerun-failed" in rerun and "-j1" in rerun
    entry = rig.store()["alltests-BagiStressControlSmoke"]
    assert entry["title"] == "alltests: BagiStressControlSmoke is flaky"
    assert "`Failed` (`macos-debug-all`)" in entry["body"] and "(first run)" in entry["body"]
    assert "flaky" in capsys.readouterr().out
    verdict = alltests_results.check(rig.repo, rig.work / alltests_results.RESULTS_FILE_NAME, changes=lambda *_: [])
    assert verdict.green and "flaky there: BagiStressControlSmoke" in verdict.message


@pytest.mark.parametrize("name", [CASE_A, "Core.Sorts"])
def test_a_crash_is_red_whatever_the_rerun_says(rig, monkeypatch, name):
    if name == CASE_A:
        shards(monkeypatch)
    monkeypatch.setenv("FAKE_CRASH", name)
    assert rig.run() == alltests.EXIT_RED
    result = rig.results()["results"][rig.first]
    assert (result["failed"], result["flaky"]) == ([name], [])
    body = rig.store()[alltests.entry_id(name)]["body"]
    assert "It crashed" in body and "never returns (first run)" in body
    assert not alltests_results.check(rig.repo, rig.work / alltests_results.RESULTS_FILE_NAME, changes=lambda *_: []).green


def test_a_crash_after_the_last_case_is_the_shards_own_failure(rig, monkeypatch):
    shards(monkeypatch)
    monkeypatch.setenv("FAKE_CRASH", "BagiEngineTests.Shard0")
    monkeypatch.setenv("FAKE_FLAKY", CASE_A)
    assert rig.run() == alltests.EXIT_RED
    result = rig.results()["results"][rig.first]
    assert (result["failed"], result["flaky"]) == (["BagiEngineTests.Shard0"], [CASE_A])


def test_a_timeout_that_passes_alone_is_flaky(rig, monkeypatch):
    shards(monkeypatch)
    monkeypatch.setenv("FAKE_TIMEOUT", CASE_A)
    assert rig.run() == alltests.EXIT_GREEN
    result = rig.results()["results"][rig.first]
    assert result["flakyWhy"] == {CASE_A: dict.fromkeys(BOTH, "Timeout")}
    assert rig.store()[ENTRY_A]["title"] == f"alltests: {CASE_A} is flaky"


def test_a_test_that_the_rerun_skips_is_failed(rig, monkeypatch):
    monkeypatch.setenv("FAKE_FLAKY", "Core.Sorts")
    monkeypatch.setenv("FAKE_SKIPPED_AGAIN", "Core.Sorts")
    assert rig.run() == alltests.EXIT_RED
    result = rig.results()["results"][rig.first]
    assert (result["failed"], result["flaky"]) == (["Core.Sorts"], [])


def test_flaky_tests_past_the_limit_are_named_without_an_entry(rig, monkeypatch, capsys):
    monkeypatch.setenv("FAKE_FLAKY", "Core.Adds,Core.Sorts")
    assert rig.run("--max-entries", "1") == alltests.EXIT_GREEN
    assert list(rig.store()) == ["alltests-Core-Adds"]
    assert "past --max-entries: Core.Sorts" in capsys.readouterr().out


def test_a_flaky_test_without_the_store_is_drafted_and_the_run_stays_green(rig, monkeypatch):
    monkeypatch.setenv("FAKE_TODO_DOWN", "1")
    monkeypatch.setenv("FAKE_FLAKY", "Core.Sorts")
    assert rig.run() == alltests.EXIT_GREEN
    assert rig.drafts() == ["alltests-Core-Sorts.md"]
    assert rig.results()["results"][rig.first]["entries"] == ["alltests-Core-Sorts (not filed)"]


def test_the_title_of_an_entry_follows_the_test_unless_a_person_wrote_it(rig, monkeypatch):
    monkeypatch.setenv("FAKE_FLAKY", "Core.Sorts")
    rig.run()
    monkeypatch.delenv("FAKE_FLAKY")
    monkeypatch.setenv("FAKE_FAILING", "Core.Sorts")
    commit(rig.repo, "second")
    rig.run()
    store = rig.store()
    assert store["alltests-Core-Sorts"]["title"] == "alltests: Core.Sorts fails"
    store["alltests-Core-Sorts"]["title"] = "Sorting is unstable"
    (rig.tmp / "store.json").write_text(json.dumps(store), encoding="utf-8")
    commit(rig.repo, "third")
    rig.run()
    assert rig.store()["alltests-Core-Sorts"]["title"] == "Sorting is unstable"


def shards(monkeypatch, *cases: tuple[str, ...]) -> None:
    """The tests are gtest shards, one per argument, holding the named cases."""
    cases = cases or (("Core.A", "Core.B"), ("Core.C",))
    monkeypatch.setenv("FAKE_TESTS", ",".join(f"BagiEngineTests.Shard{index}" for index in range(len(cases))))
    monkeypatch.setenv("FAKE_CASES", ",".join(f"BagiEngineTests.Shard{index}={case}" for index, held in enumerate(cases) for case in held))


def test_two_cases_of_one_shard_are_two_entries_with_their_own_output(rig, monkeypatch):
    shards(monkeypatch)
    monkeypatch.setenv("FAKE_FAILING", f"{CASE_A},{CASE_B}")
    assert rig.run() == alltests.EXIT_RED
    assert rig.results()["results"][rig.first]["failed"] == [CASE_A, CASE_B]
    assert sorted(rig.store()) == [ENTRY_A, "alltests-BagiEngineTests-Core-B"]
    body = rig.store()[ENTRY_A]["body"]
    assert "Expected: Core.A (rerun)" in body and "Core.B" not in body
    assert "`cmake --preset macos-debug && cmake --build --preset macos-debug` on that commit, then `bin/BagiEngineTests " \
           "--gtest_filter='Core.A'` from `build/macos-debug`." in body


def test_a_case_that_moves_to_another_shard_keeps_its_entry_and_its_first_commit(rig, monkeypatch):
    shards(monkeypatch, ("Core.A", "Core.B"), ("Core.C",))
    monkeypatch.setenv("FAKE_FAILING", CASE_A)
    rig.run()
    second = commit(rig.repo, "second")
    shards(monkeypatch, ("Core.B",), ("Core.A", "Core.C"))
    rig.run()
    assert list(rig.store()) == [ENTRY_A] and rig.store()[ENTRY_A]["version"] == 2
    assert f"First seen failing at `{rig.first[:12]}`; last at `{second[:12]}`" in rig.store()[ENTRY_A]["body"]
    assert rig.results()["failing"][CASE_A]["since"] == rig.first


def test_one_case_failing_at_first_and_another_only_in_the_rerun_is_no_failure_of_either(rig, monkeypatch):
    shards(monkeypatch)
    monkeypatch.setenv("FAKE_FLAKY", CASE_A)
    monkeypatch.setenv("FAKE_LATE", CASE_B)
    assert rig.run() == alltests.EXIT_GREEN
    result = rig.results()["results"][rig.first]
    assert (result["failed"], result["flaky"]) == ([], [CASE_A, CASE_B])


def test_a_case_that_fails_only_in_the_rerun_is_failed_when_a_crash_kept_it_from_running(rig, monkeypatch):
    shards(monkeypatch)
    monkeypatch.setenv("FAKE_CRASH", CASE_A)
    monkeypatch.setenv("FAKE_LATE", CASE_B)
    assert rig.run() == alltests.EXIT_RED
    assert rig.results()["results"][rig.first]["failed"] == [CASE_A, CASE_B]


def test_a_case_that_the_rerun_skips_stays_failed_with_the_first_output(rig, monkeypatch):
    shards(monkeypatch)
    monkeypatch.setenv("FAKE_FLAKY", CASE_A)
    monkeypatch.setenv("FAKE_SKIPPED_AGAIN", CASE_A)
    assert rig.run() == alltests.EXIT_RED
    assert rig.results()["results"][rig.first]["failed"] == [CASE_A]
    assert "Expected: Core.A (first run)" in rig.store()[ENTRY_A]["body"]


def test_a_shard_that_fails_with_every_case_passing_keeps_its_own_name(rig, monkeypatch):
    shards(monkeypatch)
    monkeypatch.setenv("FAKE_FAILING", "BagiEngineTests.Shard1")
    assert rig.run() == alltests.EXIT_RED
    assert rig.results()["results"][rig.first]["failed"] == ["BagiEngineTests.Shard1"]
    assert "-R '^BagiEngineTests\\.Shard1$'" in rig.store()["alltests-BagiEngineTests-Shard1"]["body"]


def test_a_preset_that_passed_the_case_is_said_to(rig, monkeypatch):
    shards(monkeypatch)
    monkeypatch.setenv("FAKE_FAILING", f"{CASE_A}@macos-profile-all")
    assert rig.run() == alltests.EXIT_RED
    assert "It does not fail with `macos-debug-all`." in rig.store()[ENTRY_A]["body"]


def test_both_ctest_calls_keep_the_whole_output(rig, monkeypatch):
    monkeypatch.setenv("FAKE_FAILING", "Core.Sorts")
    rig.run()
    calls = rig.calls("ctest")
    assert any("--rerun-failed" in call for call in calls)
    for call in calls:
        for option in alltests.parsers.CTEST_OUTPUT_OPTIONS:
            assert call[call.index(option) + 1] == str(alltests.parsers.CTEST_OUTPUT_LIMIT_BYTES)


def test_a_skipped_test_is_counted_and_named_and_leaves_the_run_green(rig, monkeypatch, capsys):
    monkeypatch.setenv("FAKE_SKIPPED", "Core.Sorts")
    assert rig.run() == alltests.EXIT_GREEN
    assert rig.results()["results"][rig.first]["skipped"] == ["Core.Sorts"]
    assert "8 tests, 1 skipped: Core.Sorts" in capsys.readouterr().out


def test_a_skipped_smoke_test_makes_the_run_red_and_files_it_with_the_reason(rig, monkeypatch, capsys):
    monkeypatch.setenv("FAKE_SKIPPED", "BagiStressControlSmoke")
    assert rig.run() == alltests.EXIT_RED
    result = rig.results()["results"][rig.first]
    assert (result["status"], result["failed"]) == ("red", ["BagiStressControlSmoke"])
    assert alltests.SMOKE_SKIPPED in rig.store()["alltests-BagiStressControlSmoke"]["body"]
    assert "smoke tests were skipped" in capsys.readouterr().out


def test_a_broken_build_is_one_entry_and_runs_no_test(rig, monkeypatch):
    monkeypatch.setenv("FAKE_FAIL_STEP", "build")
    assert rig.run() == alltests.EXIT_RED
    assert rig.calls("ctest") == []
    entry = rig.store()["alltests-build"]
    assert "src/Broken.cpp:12: error" in entry["body"]
    assert rig.results()["results"][rig.first]["failed"] == ["<build>"]


def test_more_failures_than_the_limit_file_one_entry_that_lists_them(rig, monkeypatch):
    monkeypatch.setenv("FAKE_FAILING", TESTS)
    assert rig.run("--max-entries", "2") == alltests.EXIT_RED
    assert list(rig.store()) == ["alltests-many-failures"]
    assert "`Core.Adds`" in rig.store()["alltests-many-failures"]["body"]


def test_a_dry_run_writes_neither_the_store_nor_the_results(rig, monkeypatch, capsys):
    monkeypatch.setenv("FAKE_FAILING", "Core.Adds")
    assert rig.run("--dry-run") == alltests.EXIT_RED
    assert rig.store() == {}
    assert [call[3] for call in rig.calls("todo")] == ["show"]
    assert not (rig.work / alltests_results.RESULTS_FILE_NAME).exists()
    out = capsys.readouterr().out
    assert "would run: todo --actor alltests add alltests-Core-Adds" in out
    assert "+ (" in out and "macos-debug-all" in out


def test_a_green_run_clears_the_failing_tests_so_a_new_failure_starts_a_new_range(rig, monkeypatch):
    monkeypatch.setenv("FAKE_FAILING", "Core.Adds")
    rig.run()
    assert "Core.Adds" in rig.results()["failing"]
    monkeypatch.delenv("FAKE_FAILING")
    commit(rig.repo, "second")
    rig.run()
    assert rig.results()["failing"] == {}


def test_a_submodule_is_cloned_from_the_local_checkout(rig, tmp_path):
    library = tmp_path / "library"
    library.mkdir()
    git(library, "init", "-q", "-b", "main")
    pinned = commit(library, "lib")
    git(rig.repo, "-c", "protocol.file.allow=always", "submodule", "add", "-q", str(library), "external/lib")
    git(rig.repo, "commit", "-q", "-m", "submodule")
    commit(library, "later")
    # The library's own folder goes away: only the checkout's copy can serve the clone
    os.rename(library, tmp_path / "gone")
    assert rig.run() == alltests.EXIT_GREEN
    copy = rig.work / "worktree" / "external" / "lib"
    assert git(copy, "rev-parse", "HEAD") == pinned
    assert (copy / "lib.txt").read_text(encoding="utf-8") == "lib"


def test_a_submodule_clone_of_read_only_files_is_replaced_when_the_commit_moves_past_it(rig, tmp_path, monkeypatch):
    library = tmp_path / "library"
    library.mkdir()
    git(library, "init", "-q", "-b", "main")
    commit(library, "lib")
    git(rig.repo, "-c", "protocol.file.allow=always", "submodule", "add", "-q", str(library), "external/lib")
    git(rig.repo, "commit", "-q", "-m", "submodule")
    assert rig.run() == alltests.EXIT_GREEN
    moved = commit(rig.repo / "external" / "lib", "later")
    git(rig.repo, "commit", "-q", "-am", "the submodule moved")
    unlink = os.unlink

    def as_windows(path, *, dir_fd=None):
        if not os.stat(path, dir_fd=dir_fd, follow_symlinks=False).st_mode & stat.S_IWRITE:
            raise PermissionError(f"read-only: {path}")
        unlink(path, dir_fd=dir_fd)

    monkeypatch.setattr(os, "unlink", as_windows)
    assert rig.run() == alltests.EXIT_GREEN  # git writes its objects read-only
    assert git(rig.work / "worktree" / "external" / "lib", "rev-parse", "HEAD") == moved


def test_the_venv_of_the_repository_and_of_its_engine_is_linked_so_the_configure_finds_its_python(rig, tmp_path):
    engine = tmp_path / "engine-origin"
    engine.mkdir()
    git(engine, "init", "-q", "-b", "main")
    commit(engine, "engine")
    git(rig.repo, "-c", "protocol.file.allow=always", "submodule", "add", "-q", str(engine), "engine")
    git(rig.repo, "commit", "-q", "-m", "engine")
    for folder in (rig.repo / ".venv", rig.repo / "engine" / ".venv"):
        (folder / "bin").mkdir(parents=True)
    assert rig.run() == alltests.EXIT_GREEN
    for folder in alltests.VENV_FOLDERS:
        link = rig.work / "worktree" / folder
        assert link.is_symlink() and link.resolve() == (rig.repo / folder).resolve()


def test_a_run_started_in_a_worktree_takes_the_venv_of_the_main_checkout_when_told(rig, tmp_path):
    (rig.repo / ".venv" / "bin").mkdir(parents=True)
    worktree = tmp_path / "pipeline-tests"
    git(rig.repo, "worktree", "add", "-q", "--detach", str(worktree))
    assert rig.run("--repo", str(worktree), "--main-checkout") == alltests.EXIT_GREEN
    assert (rig.work / "worktree" / ".venv").resolve() == (rig.repo / ".venv").resolve()


def test_a_venv_the_worktree_has_is_kept_and_a_dangling_link_is_made_again(rig):
    (rig.repo / ".venv").mkdir()
    rig.run()
    worktree_venv = rig.work / "worktree" / ".venv"
    worktree_venv.unlink()
    worktree_venv.symlink_to(rig.tmp / "gone", target_is_directory=True)
    rig.run()
    assert worktree_venv.resolve() == (rig.repo / ".venv").resolve()
    worktree_venv.unlink()
    (worktree_venv / "bin").mkdir(parents=True)
    rig.run()
    assert not worktree_venv.is_symlink() and (worktree_venv / "bin").is_dir()


def test_a_missing_base_branch_is_an_error_and_records_nothing(rig, capsys):
    assert rig.run("--base", "nope") == alltests.EXIT_ERROR
    assert "has no commit branch nope" in capsys.readouterr().err
    assert not rig.work.joinpath(alltests_results.RESULTS_FILE_NAME).exists()


def test_a_live_lock_refuses_a_second_run(rig, capsys):
    rig.work.mkdir(parents=True)
    (rig.work / "alltests.lock").write_text(str(os.getppid()), encoding="utf-8")
    assert rig.run() == alltests.EXIT_ERROR
    assert "another alltests run" in capsys.readouterr().err


def test_a_second_holder_between_the_read_and_the_write_of_the_first_is_refused(tmp_path, monkeypatch):
    path = tmp_path / alltests.LOCK_FILE
    real_read, refused = alltests.read_lock, []

    def read_then_race(lock_file):
        found = real_read(lock_file)
        monkeypatch.setattr(alltests, "read_lock", real_read)
        with pytest.raises(alltests.RunError), alltests.Lock(lock_file, "second"):
            pass
        refused.append(True)
        return found

    monkeypatch.setattr(alltests, "read_lock", read_then_race)
    with alltests.Lock(path, "first"):
        assert refused and alltests.read_lock(path)[1] == "first"
    assert not path.exists()


def test_a_run_leaves_the_lock_file_that_another_run_put_in_its_place(tmp_path):
    path = tmp_path / alltests.LOCK_FILE
    with alltests.Lock(path, "mine"):
        # As a run of an older engine does, which takes no guard
        path.write_text(f"{os.getppid()}\ntheirs\n", encoding="utf-8")
    assert alltests.read_lock(path) == (os.getppid(), "theirs", "")


def test_the_lock_of_a_killed_holder_is_taken_over(tmp_path):
    path = tmp_path / alltests.LOCK_FILE
    script = ("import pathlib, sys, time; sys.path.insert(0, sys.argv[1]); import alltests; "
              "alltests.Lock(pathlib.Path(sys.argv[2]), 'killed').__enter__(); print('held', flush=True); time.sleep(600)")
    holder = subprocess.Popen([sys.executable, "-c", script, str(TESTS_DIR.parent), str(path)], stdout=subprocess.PIPE, text=True)
    try:
        assert holder.stdout.readline() == "held\n"
        message = path.read_text(encoding="utf-8")
        # The guard holds the folder by itself
        path.unlink()
        with pytest.raises(alltests.RunError), alltests.Lock(path):
            pass
        path.write_text(message, encoding="utf-8")
    finally:
        holder.kill()
        holder.wait()
        holder.stdout.close()
    with alltests.Lock(path, "next"):
        assert alltests.read_lock(path)[:2] == (os.getpid(), "next")


def test_a_run_with_wait_waits_for_a_holder_that_has_not_written_its_lock_file(tmp_path, monkeypatch, capsys):
    path = tmp_path / alltests.LOCK_FILE
    ahead = alltests.Lock(path)
    assert ahead.guard.try_acquire()
    monkeypatch.setattr(alltests, "pause", lambda seconds: ahead.guard.release())
    with alltests.Lock(path, "next", wait=True):
        assert alltests.read_lock(path)[1] == "next"
    assert "waiting for the run of another commit to end" in capsys.readouterr().out


def test_show_output_prints_every_step_beside_its_log_file(rig, monkeypatch, capsys):
    shown = []
    real = alltests.run_logged
    monkeypatch.setattr(alltests, "run_logged", lambda command, cwd, log, show=False: shown.append((log.stem, show)) or real(command, cwd, log, show))
    monkeypatch.setenv("FAKE_FAILING", "Core.Sorts")
    assert rig.run("--show-output") == alltests.EXIT_RED
    assert shown == [("configure", True), ("build", True), ("ctest", True), ("rerun", True),
                     ("configure", True), ("build", True), ("ctest", True), ("rerun", True)]

    command = [sys.executable, "-c", "import sys; print('[1/2] one'); sys.stdout.flush(); print('two', file=sys.stderr); sys.exit(3)"]
    for show in (False, True):
        capsys.readouterr()
        assert real(command, rig.tmp, rig.tmp / "step.log", show) == 3
        assert (rig.tmp / "step.log").read_text(encoding="utf-8").splitlines() == ["[1/2] one", "two"]
        assert capsys.readouterr().out.splitlines()[1:] == (["[1/2] one", "two"] if show else [])


def test_a_run_with_wait_waits_for_the_live_lock_then_takes_the_result_it_recorded(rig, monkeypatch, capsys):
    rig.work.mkdir(parents=True)
    lock = rig.work / alltests.LOCK_FILE
    lock.write_text(f"{os.getppid()}\n{rig.first}\n", encoding="utf-8")
    assert alltests.running_commit(rig.work) == rig.first

    def first_run_ends(seconds):
        data = alltests_results.empty_results("Game")
        data["results"][rig.first] = {"status": "green", "presets": BOTH, "finished": "then"}
        alltests_results.save(rig.work / alltests_results.RESULTS_FILE_NAME, data)
        lock.unlink()

    monkeypatch.setattr(alltests, "pause", first_run_ends)
    assert rig.run("--wait") == alltests.EXIT_GREEN
    assert rig.calls("cmake") == [] and rig.calls("ctest") == []
    out = capsys.readouterr().out
    assert f"waiting for the run of {rig.first[:12]}" in out and "no second run" in out
    assert not lock.exists() and alltests.running_commit(rig.work) is None


def test_a_run_with_wait_after_a_run_of_another_commit_runs_its_own(rig, monkeypatch):
    rig.work.mkdir(parents=True)
    lock = rig.work / alltests.LOCK_FILE
    lock.write_text(f"{os.getppid()}\nother\n", encoding="utf-8")
    monkeypatch.setattr(alltests, "pause", lambda seconds: lock.unlink())
    assert rig.run("--wait") == alltests.EXIT_GREEN
    assert rig.calls("ctest") and rig.results()["results"][rig.first]["status"] == "green"


def test_a_red_result_is_taken_as_red_by_a_run_with_wait(rig, monkeypatch):
    monkeypatch.setenv("FAKE_FAILING", "Core.Adds")
    assert rig.run() == alltests.EXIT_RED
    runs = len(rig.calls("ctest"))
    assert rig.run("--wait") == alltests.EXIT_RED
    assert len(rig.calls("ctest")) == runs


def forget_presets(rig: Rig) -> None:
    """Every full record of the results file as a run that did not name its presets wrote it."""
    data = rig.results()
    for record in data["results"].values():
        del record["presets"]
    alltests_results.save(rig.work / alltests_results.RESULTS_FILE_NAME, data)


def test_a_run_with_wait_runs_again_over_a_record_that_does_not_name_its_presets(rig):
    rig.run()
    forget_presets(rig)
    runs = len(rig.calls("ctest"))
    assert rig.run("--wait") == alltests.EXIT_GREEN
    assert len(rig.calls("ctest")) == runs + len(BOTH)
    assert rig.results()["results"][rig.first]["presets"] == BOTH


def forget_profile_preset(rig: Rig) -> None:
    """Every full record of the results file as a run that left the profile preset out wrote it."""
    data = rig.results()
    for record in data["results"].values():
        record["presets"] = record["presets"][:1]
    alltests_results.save(rig.work / alltests_results.RESULTS_FILE_NAME, data)


@pytest.mark.parametrize("forget", [forget_presets, forget_profile_preset])
def test_a_green_record_that_is_not_full_does_not_start_the_range(rig, monkeypatch, forget):
    rig.run()
    forget(rig)
    commit(rig.repo, "second")
    monkeypatch.setenv("FAKE_FAILING", "Core.Sorts")
    rig.run()
    assert "the range is unknown" in rig.store()["alltests-Core-Sorts"]["body"]


def test_the_lock_names_the_commit_while_the_run_holds_it(rig, monkeypatch):
    seen = []
    original = alltests.build_and_test
    monkeypatch.setattr(alltests, "build_and_test", lambda *a: (seen.append(alltests.running_commit(rig.work)), original(*a))[1])
    assert rig.run() == alltests.EXIT_GREEN
    assert seen == [rig.first] * 2 and alltests.running_commit(rig.work) is None


@pytest.mark.parametrize("test, expected", [
    ("Core.Adds", "alltests-Core-Adds"),
    ("Suite/Name.Case/3", "alltests-Suite-Name-Case-3"),
    ("<build>", "alltests-build"),
])
def test_entry_ids_hold_only_the_characters_the_store_takes(test, expected):
    assert alltests.entry_id(test) == expected


def test_two_long_names_that_share_a_prefix_get_two_ids():
    first, second = "A" * 100 + ".One", "A" * 100 + ".Two"
    assert alltests.entry_id(first) != alltests.entry_id(second)
    assert len(alltests.entry_id(first)) <= alltests.MAX_ID_LENGTH


@pytest.mark.parametrize("test, expected", [
    ("Core.Adds", "alltests-mahjong-Core-Adds"),
    ("<build>", "alltests-mahjong-build"),
    ("<many>", "alltests-mahjong-many-failures"),
])
def test_an_id_of_another_area_than_the_engines_carries_the_area(test, expected):
    assert alltests.entry_id(test, "mahjong") == expected
    assert alltests.entry_id(test) == alltests.entry_id(test, "engine") != expected


def test_long_names_of_a_game_area_keep_the_limit_and_stay_apart():
    first, second = "A" * 100 + ".One", "A" * 100 + ".Two"
    ids = [alltests.entry_id(name, "mahjong") for name in (first, second)]
    assert ids[0] != ids[1] and all(entry.startswith("alltests-mahjong-") and len(entry) <= alltests.MAX_ID_LENGTH for entry in ids)


def test_the_build_and_many_failures_ids_of_a_long_area_keep_the_limit_and_stay_apart():
    ids = [alltests.entry_id(name, "a" * 100) for name in (alltests.BUILD_FAILURE, alltests.MANY_FAILURES)]
    assert ids[0] != ids[1] and all(len(entry) <= alltests.MAX_ID_LENGTH for entry in ids)


def test_a_game_failure_files_its_own_entry_and_leaves_the_engines_of_the_same_test(rig, monkeypatch):
    monkeypatch.setenv("FAKE_FAILING", "Core.Sorts")
    rig.run()
    commit(rig.repo, "second")
    assert rig.run("--area", "mahjong") == alltests.EXIT_RED
    store = rig.store()
    assert sorted(store) == ["alltests-Core-Sorts", "alltests-mahjong-Core-Sorts"]
    assert (store["alltests-Core-Sorts"]["area"], store["alltests-Core-Sorts"]["version"]) == ("engine", 1)
    assert store["alltests-mahjong-Core-Sorts"]["area"] == "mahjong"


def test_an_entry_of_another_area_is_not_edited_and_becomes_a_draft(rig, monkeypatch, capsys):
    monkeypatch.setenv("FAKE_FAILING", "Core.Sorts")
    (rig.tmp / "store.json").write_text(json.dumps({"alltests-mahjong-Core-Sorts": {
        "area": "engine", "title": "t", "status": "closed", "version": 4, "body": "engine's"}}), encoding="utf-8")
    assert rig.run("--area", "mahjong") == alltests.EXIT_RED
    entry = rig.store()["alltests-mahjong-Core-Sorts"]
    assert (entry["status"], entry["version"], entry["body"]) == ("closed", 4, "engine's")
    assert [call[3] for call in rig.calls("todo")] == ["show"]
    assert rig.drafts() == ["alltests-mahjong-Core-Sorts.md"]
    assert "belongs to the area engine, not mahjong" in capsys.readouterr().out
    assert rig.results()["results"][rig.first]["entries"] == ["alltests-mahjong-Core-Sorts (not filed)"]


def test_a_suite_runs_its_test_preset_and_is_recorded_apart_from_the_full_run(rig, monkeypatch, capsys):
    monkeypatch.setenv("FAKE_FLAKY", "Core.Adds")
    assert rig.run("--suite", "apk") == alltests.EXIT_GREEN
    assert [call[1:] for call in rig.calls("cmake")] == [["--preset", "macos-debug"], ["--build", "--preset", "macos-debug"]]
    assert [call[1:3] for call in rig.calls("ctest")] == [["--preset", "macos-debug-apk"]] * 2
    data = rig.results()
    assert data["results"] == {} and data["failing"] == {}
    record = data["suites"]["apk"]["results"][rig.first]
    assert (record["status"], record["suite"], record["preset"]) == ("green", "apk", "macos-debug-apk")
    assert "presets" not in record
    assert "preset macos-debug-apk, work folder" in capsys.readouterr().out
    gate = functools.partial(alltests_results.check, rig.repo, rig.work / alltests_results.RESULTS_FILE_NAME, changes=lambda *_: [])
    assert gate(suite="apk").green and not gate().green


def test_a_full_run_writes_the_results_file_and_the_lock_without_a_word_of_suites(rig, monkeypatch):
    seen = []
    original = alltests.build_and_test
    lock = rig.work / alltests.LOCK_FILE
    monkeypatch.setattr(alltests, "build_and_test", lambda *a: (seen.append(lock.read_text(encoding="utf-8")), original(*a))[1])
    assert rig.run() == alltests.EXIT_GREEN
    assert seen == [f"{os.getpid()}\n{rig.first}\n"] * 2
    data = rig.results()
    assert "suites" not in data and "suite" not in data["results"][rig.first]


def test_a_red_suite_leaves_the_green_full_record_and_the_gate_green(rig, monkeypatch):
    rig.run()
    full = rig.results()["results"]
    monkeypatch.setenv("FAKE_FAILING", "Core.Sorts")
    assert rig.run("--suite", "apk") == alltests.EXIT_RED
    data = rig.results()
    assert data["results"] == full and data["failing"] == {}
    assert data["suites"]["apk"]["results"][rig.first]["status"] == "red"
    assert alltests_results.check(rig.repo, rig.work / alltests_results.RESULTS_FILE_NAME, changes=lambda *_: []).green


def test_a_suite_keeps_its_own_failing_tests_and_a_green_full_run_empties_them(rig, monkeypatch):
    monkeypatch.setenv("FAKE_FAILING", "Core.Adds")
    rig.run()
    second = commit(rig.repo, "second")
    monkeypatch.setenv("FAKE_FAILING", "Core.Sorts")
    assert rig.run("--suite", "apk") == alltests.EXIT_RED
    data = rig.results()
    assert list(data["failing"]) == ["Core.Adds"]
    assert data["suites"]["apk"]["failing"] == {"Core.Sorts": {"since": second, "entry": "alltests-Core-Sorts"}}
    body = rig.store()["alltests-Core-Sorts"]["body"]
    assert "in the `apk` suite run (`macos-debug-apk`)" in body and "ctest --preset macos-debug-apk -R" in body
    commit(rig.repo, "third")
    monkeypatch.setenv("FAKE_FAILING", "Core.Adds")
    assert rig.run() == alltests.EXIT_RED
    assert list(rig.results()["suites"]["apk"]["failing"]) == ["Core.Sorts"]
    monkeypatch.delenv("FAKE_FAILING")
    fourth = commit(rig.repo, "fourth")
    assert rig.run() == alltests.EXIT_GREEN
    assert rig.results()["suites"]["apk"]["failing"] == {}
    fifth = commit(rig.repo, "fifth")
    monkeypatch.setenv("FAKE_FAILING", "Core.Sorts")
    rig.run("--suite", "apk")
    # The green of the full run is the suite's last green too
    body = rig.store()["alltests-Core-Sorts"]["body"]
    assert f"First seen failing at `{fifth[:12]}`" in body and f"`{fourth[:12]}..{fifth[:12]}`, 1" in body


def test_the_green_of_a_suite_starts_its_range_but_not_the_full_runs(rig, monkeypatch):
    assert rig.run("--suite", "apk") == alltests.EXIT_GREEN
    second = commit(rig.repo, "second")
    monkeypatch.setenv("FAKE_FAILING", "Core.Sorts")
    rig.run()
    assert "the range is unknown" in rig.store()["alltests-Core-Sorts"]["body"]
    rig.run("--suite", "apk")
    assert f"`{rig.first[:12]}..{second[:12]}`, 1" in rig.store()["alltests-Core-Sorts"]["body"]


def test_the_drafts_of_a_suite_do_not_replace_those_of_the_full_run(rig, monkeypatch):
    monkeypatch.setenv("FAKE_TODO_DOWN", "1")
    monkeypatch.setenv("FAKE_FAILING", "Core.Adds")
    rig.run()
    monkeypatch.setenv("FAKE_FAILING", "Core.Sorts")
    rig.run("--suite", "apk")
    assert rig.drafts() == ["alltests-Core-Adds.md"]
    assert rig.drafts("entries-apk") == ["alltests-Core-Sorts.md"]


def test_a_suite_run_with_wait_takes_a_green_full_record(rig):
    rig.run()
    runs = len(rig.calls("ctest"))
    assert rig.run("--suite", "apk", "--wait") == alltests.EXIT_GREEN
    assert len(rig.calls("ctest")) == runs and "suites" not in rig.results()


def test_a_suite_run_with_wait_does_not_take_a_red_full_record_but_takes_its_own_red_one(rig, monkeypatch):
    monkeypatch.setenv("FAKE_FAILING", "Core.Adds")
    rig.run()
    monkeypatch.setenv("FAKE_FAILING", "Core.Sorts")
    assert rig.run("--suite", "apk", "--wait") == alltests.EXIT_RED
    runs = len(rig.calls("ctest"))
    assert rig.calls("ctest")[-1][1:3] == ["--preset", "macos-debug-apk"]
    assert rig.run("--suite", "apk", "--wait") == alltests.EXIT_RED
    assert len(rig.calls("ctest")) == runs


def test_a_full_run_with_wait_ignores_the_record_of_a_suite(rig):
    rig.run("--suite", "apk")
    assert rig.run("--wait") == alltests.EXIT_GREEN
    assert [call[2] for call in rig.calls("ctest")][-2:] == BOTH
    assert rig.first in rig.results()["results"]


def test_a_suite_run_that_cannot_run_records_nothing(rig, monkeypatch):
    rig.run()
    full = rig.results()

    def broken(*args):
        raise alltests.RunError("boom")

    monkeypatch.setattr(alltests, "build_and_test", broken)
    assert rig.run("--suite", "apk") == alltests.EXIT_ERROR
    assert rig.results() == full


@pytest.mark.parametrize("waited, suite, answers", [
    ("", "", True), ("", "apk", True), ("apk", "apk", True), ("apk", "", False), ("apk", "web", False),
])
def test_a_live_run_is_going_for_a_suite_when_its_result_can_answer(rig, waited, suite, answers):
    rig.work.mkdir(parents=True)
    with alltests.Lock(rig.work / alltests.LOCK_FILE, rig.first, suite=waited):
        assert alltests.running_commit(rig.work, suite) == (rig.first if answers else None)


def test_a_suite_that_holds_no_test_is_an_error_and_records_nothing(rig, monkeypatch, capsys):
    monkeypatch.setenv("FAKE_TESTS", "")
    assert rig.run("--suite", "apk") == alltests.EXIT_ERROR
    assert "macos-debug-apk ran no test" in capsys.readouterr().err
    assert not (rig.work / alltests_results.RESULTS_FILE_NAME).exists()


@pytest.mark.parametrize("name", ["all", "", "APK", "-apk", "apk suite", "a/b"])
def test_a_name_that_is_no_suite_is_an_argument_error(rig, name):
    with pytest.raises(SystemExit) as error:
        rig.run(f"--suite={name}")
    assert error.value.code == 2
    assert rig.calls("cmake") == []


def test_the_ledger_of_a_suite_is_trimmed_like_the_full_runs(tmp_path, monkeypatch):
    monkeypatch.setattr(alltests_results, "MAX_RESULTS", 2)
    data = alltests_results.empty_results("Game")
    held = alltests_results.ledger(data, "apk")["results"]
    for when in ("1", "2", "3"):
        held[when * 40] = {"status": "green", "finished": when}
    alltests_results.save(tmp_path / "r.json", data)
    assert sorted(alltests_results.load(tmp_path / "r.json")["suites"]["apk"]["results"]) == ["2" * 40, "3" * 40]


# What ctest 4.2 writes with --output-junit for a passing, a failing and a skipped test
REAL_JUNIT = """<?xml version="1.0" encoding="UTF-8"?>
<testsuite name="(empty)"
	tests="3"
	failures="1"
	skipped="1"
	>
	<testcase name="Good.Case" classname="Good.Case" time="0.00254662" status="run">
		<properties/>
		<system-out>fine
</system-out>
	</testcase>
	<testcase name="Bad/Case.0" classname="Bad/Case.0" time="0.00233746" status="fail">
		<failure message="Failed"/>
		<properties/>
		<system-out>line1 &lt;a &amp; b&gt;
boom
</system-out>
	</testcase>
	<testcase name="Skip" classname="Skip" time="0.00262896" status="notrun">
		<skipped message="SKIP_RETURN_CODE=77"/>
		<properties/>
		<system-out></system-out>
	</testcase>
</testsuite>
"""


def test_the_junit_of_ctest_gives_the_failed_names_the_count_and_the_output(tmp_path):
    path = tmp_path / "ctest.xml"
    path.write_text(REAL_JUNIT, encoding="utf-8")
    assert alltests.read_junit(path) == (["Bad/Case.0"], 3, {"Bad/Case.0": "line1 <a & b>\nboom\n"}, ["Skip"], {}, ["Good.Case"],
                                         {"Bad/Case.0": "Failed"}, set(), [])


def test_a_skipped_test_labelled_smoke_is_read_from_the_labels_ctest_writes(tmp_path):
    path = tmp_path / "ctest.xml"
    path.write_text(REAL_JUNIT.replace("<properties/>\n\t\t<system-out></system-out>",
                                       '<properties>\n\t\t\t<property name="cmake_labels" value="smoke;extended"/>\n\t\t</properties>\n\t\t<system-out>gone</system-out>'),
                    encoding="utf-8")
    assert alltests.read_junit(path).smoke_skipped == {"Skip": "gone"}


@pytest.mark.parametrize("built", [True, False], ids=["backend unavailable", "executable missing"])
def test_a_skip_of_the_stress_smoke_fails_a_run_only_without_its_executable(tmp_path, monkeypatch, capsys, built):
    spec = importlib.util.spec_from_file_location("stress_smoke", STRESS_SMOKE)
    stress = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(stress)

    def unavailable(*args, **kwargs):
        raise stress.BackendUnavailable("the backend cannot start")

    monkeypatch.setattr(stress, "play_with_retry", unavailable)
    exe = tmp_path / "BagiStress"
    if built:
        exe.touch()
    monkeypatch.setattr(sys, "argv", [str(STRESS_SMOKE), "--exe", str(exe), "--part", "vulkan"])
    assert stress.main() == stress.EXIT_SKIPPED
    path = tmp_path / "ctest.xml"
    path.write_text(REAL_JUNIT.replace("<properties/>\n\t\t<system-out></system-out>",
                                       '<properties>\n\t\t\t<property name="cmake_labels" value="smoke"/>\n\t\t</properties>\n\t\t'
                                       f'<system-out>{html.escape(capsys.readouterr().out)}</system-out>'),
                    encoding="utf-8")
    junit = alltests.read_junit(path)
    assert (junit.skipped, list(junit.smoke_skipped)) == (["Skip"], [] if built else ["Skip"])


def test_the_results_file_is_saved_while_a_reader_refuses_the_replace_for_a_moment(tmp_path, monkeypatch):
    real, refused = os.replace, []

    def replace(source, target):
        if not refused:
            refused.append(target)
            raise PermissionError("a deploy reads the file")
        real(source, target)

    monkeypatch.setattr(os, "replace", replace)
    path = tmp_path / "work" / "results.json"
    alltests_results.save(path, alltests_results.empty_results("Game"))
    assert refused == [path] and alltests_results.load(path)["results"] == {}
    assert [entry.name for entry in path.parent.iterdir()] == ["results.json"]


class TestGate:
    def write(self, path: Path, commit: str, status: str) -> Path:
        data = alltests_results.empty_results("Game")
        data["results"][commit] = {"status": status, "preset": "macos-debug-all", "presets": BOTH, "finished": "now",
                                   "failed": ["X.Y"] if status == "red" else []}
        alltests_results.save(path, data)
        return path

    def test_green_passes(self, tmp_path):
        state = self.write(tmp_path / "r.json", "a" * 40, "green")
        assert alltests_results.check(tmp_path, state, head=lambda _: "a" * 40, changes=lambda *_: []).green

    def test_a_tree_with_uncommitted_changes_refuses_on_the_green_of_its_head(self, tmp_path):
        state = self.write(tmp_path / "r.json", "a" * 40, "green")
        verdict = alltests_results.check(tmp_path, state, head=lambda _: "a" * 40, changes=lambda *_: [" M a.txt"])
        assert not verdict.green and "uncommitted changes ( M a.txt)" in verdict.message

    def test_the_tree_is_read_from_git_status_less_the_untracked_files_of_the_ignored_folders(self, rig):
        assert alltests_results.uncommitted(rig.repo) == []
        (rig.repo / "first.txt").write_text("changed", encoding="utf-8")
        (rig.repo / "dist").mkdir()
        (rig.repo / "dist" / "index.html").write_text("built", encoding="utf-8")
        (rig.repo / "new.txt").write_text("new", encoding="utf-8")
        assert alltests_results.uncommitted(rig.repo, [rig.repo / "dist"]) == [" M first.txt", "?? new.txt"]
        assert "?? dist/index.html" in alltests_results.uncommitted(rig.repo)

    def test_a_tracked_change_inside_an_ignored_folder_still_counts(self, rig):
        (rig.repo / "dist").mkdir()
        commit(rig.repo, "dist/kept")
        (rig.repo / "dist" / "kept.txt").write_text("changed", encoding="utf-8")
        assert alltests_results.uncommitted(rig.repo, [rig.repo / "dist"]) == [" M dist/kept.txt"]

    def test_no_result_refuses_and_says_how_to_get_one(self, tmp_path):
        state = self.write(tmp_path / "r.json", "a" * 40, "green")
        verdict = alltests_results.check(tmp_path, state, head=lambda _: "b" * 40)
        assert not verdict.green and "alltests.py" in verdict.message and "--commit bbbbbbbbbbbb" in verdict.message

    def test_a_green_record_that_does_not_name_its_presets_passes_a_suite_but_not_the_full_run(self, tmp_path):
        data = alltests_results.empty_results("Game")
        data["results"]["a" * 40] = {"status": "green", "preset": "macos-debug-all", "finished": "then", "failed": []}
        alltests_results.save(tmp_path / "r.json", data)
        gate = functools.partial(alltests_results.check, tmp_path, tmp_path / "r.json", head=lambda _: "a" * 40, changes=lambda *_: [])
        refused = gate()
        assert not refused.green and "does not say which presets ran" in refused.message and "older engine" in refused.message
        assert "--commit aaaaaaaaaaaa" in refused.message
        assert gate(suite="apk").green

    def test_a_record_that_names_no_profile_preset_is_refused(self, tmp_path):
        data = alltests_results.empty_results("Game")
        data["results"]["a" * 40] = {"status": "green", "preset": "windows-clang-debug-all", "presets": ["windows-clang-debug-all"],
                                     "finished": "then", "failed": []}
        alltests_results.save(tmp_path / "r.json", data)
        gate = functools.partial(alltests_results.check, tmp_path, tmp_path / "r.json", head=lambda _: "a" * 40, changes=lambda *_: [])
        refused = gate()
        assert not refused.green and "it ran windows-clang-debug-all and no profile preset" in refused.message
        assert gate(suite="apk").green

    def test_red_refuses_and_names_the_failures(self, tmp_path):
        state = self.write(tmp_path / "r.json", "a" * 40, "red")
        verdict = alltests_results.check(tmp_path, state, head=lambda _: "a" * 40)
        assert not verdict.green and "X.Y" in verdict.message

    @pytest.mark.parametrize("full, own, green", [("green", None, True), ("red", "green", True), ("red", None, False),
                                                  (None, "green", True), (None, "red", False)])
    def test_a_suite_is_judged_by_a_green_full_record_else_by_its_own(self, tmp_path, full, own, green):
        data = alltests_results.empty_results("Game")
        if full:
            data["results"]["a" * 40] = {"status": full, "failed": ["Full.Case"]}
        if own:
            alltests_results.ledger(data, "apk")["results"]["a" * 40] = {"status": own, "suite": "apk", "failed": ["Apk.Case"]}
        alltests_results.save(tmp_path / "r.json", data)
        verdict = alltests_results.check(tmp_path, tmp_path / "r.json", head=lambda _: "a" * 40, changes=lambda *_: [], suite="apk")
        assert verdict.green == green and "Full.Case" not in verdict.message
        if not green:
            assert "/alltests suite=apk" in verdict.message and "--commit aaaaaaaaaaaa --suite apk" in verdict.message
        if own == "red":
            assert "alltests of the apk suite is red" in verdict.message and "Apk.Case" in verdict.message

    def test_a_folder_that_is_not_a_repository_refuses(self, tmp_path):
        assert not alltests_results.check(tmp_path / "nowhere", tmp_path / "r.json").green

    def test_the_default_file_is_shared_by_every_worktree_of_the_repository(self, rig, monkeypatch):
        monkeypatch.setenv(alltests_results.HOME_VARIABLE, str(rig.tmp / "home"))
        git(rig.repo, "worktree", "add", "-q", "--detach", str(rig.tmp / "w1"))
        assert alltests_results.default_results_file(rig.tmp / "w1") == rig.tmp / "home" / "Game" / "results.json"
        assert alltests_results.default_results_file(rig.repo) == rig.tmp / "home" / "Game" / "results.json"


def test_a_red_run_without_the_store_records_its_result_and_drafts_the_entries(rig, monkeypatch, capsys):
    monkeypatch.setenv("FAKE_TODO_DOWN", "1")
    monkeypatch.setenv("FAKE_FAILING", "Core.Adds,Core.Sorts")
    assert rig.run() == alltests.EXIT_RED
    data = rig.results()
    result = data["results"][rig.first]
    assert (result["status"], result["entries"]) == ("red", ["alltests-Core-Adds (not filed)", "alltests-Core-Sorts (not filed)"])
    assert data["failing"]["Core.Sorts"] == {"since": rig.first, "entry": "alltests-Core-Sorts"}
    assert len(rig.calls("todo")) == 1
    assert rig.drafts() == ["alltests-Core-Adds.md", "alltests-Core-Sorts.md"]
    draft = (rig.work / "logs" / alltests.DRAFTS_FOLDER / "alltests-Core-Sorts.md").read_text(encoding="utf-8")
    assert draft.startswith("# alltests: Core.Sorts fails\n\n**What is wrong:**") and "(rerun)" in draft
    said = [line for line in capsys.readouterr().out.splitlines() if "drafts in" in line]
    assert len(said) == 1 and said[0].startswith("alltests: ")
    assert "todo: the todo service does not answer" in said[0] and "running the last copy" not in said[0]
    assert str(rig.work / "logs" / alltests.DRAFTS_FOLDER) in said[0] and "/todo-add" in said[0]


def test_a_refused_write_drafts_that_entry_and_files_the_others(rig, monkeypatch, capsys):
    monkeypatch.setenv("FAKE_TODO_REFUSED", "alltests-Core-Adds")
    monkeypatch.setenv("FAKE_FAILING", "Core.Adds,Core.Sorts")
    assert rig.run() == alltests.EXIT_RED
    assert rig.results()["results"][rig.first]["entries"] == ["alltests-Core-Adds (not filed)", "alltests-Core-Sorts (filed)"]
    assert list(rig.store()) == ["alltests-Core-Sorts"] and rig.drafts() == ["alltests-Core-Adds.md"]
    assert "HTTP 409: refused" in capsys.readouterr().out


def test_a_dry_run_without_the_store_drafts_and_records_nothing(rig, monkeypatch):
    monkeypatch.setenv("FAKE_TODO_DOWN", "1")
    monkeypatch.setenv("FAKE_FAILING", "Core.Sorts")
    assert rig.run("--dry-run") == alltests.EXIT_RED
    assert not (rig.work / alltests_results.RESULTS_FILE_NAME).exists()
    assert rig.drafts() == ["alltests-Core-Sorts.md"]


def test_a_later_run_with_the_store_files_the_entry_with_the_first_failing_commit(rig, monkeypatch):
    monkeypatch.setenv("FAKE_TODO_DOWN", "1")
    monkeypatch.setenv("FAKE_FAILING", "Core.Sorts")
    rig.run()
    second = commit(rig.repo, "second")
    monkeypatch.delenv("FAKE_TODO_DOWN")
    rig.run()
    assert f"First seen failing at `{rig.first[:12]}`; last at `{second[:12]}`" in rig.store()["alltests-Core-Sorts"]["body"]
    assert rig.drafts() == []


def test_a_todo_cli_that_hangs_does_not_hold_the_run(rig, monkeypatch, capsys):
    monkeypatch.setattr(alltests, "STORE_TIMEOUT_S", 0.2)
    monkeypatch.setenv("FAKE_FAILING", "Core.Sorts")
    assert rig.run("--todo", shlex.join([sys.executable, "-c", "import time; time.sleep(60)"])) == alltests.EXIT_RED
    assert rig.drafts() == ["alltests-Core-Sorts.md"] and "no answer within" in capsys.readouterr().out


def test_the_real_todo_cli_of_a_clone_without_a_store_leaves_a_recorded_run_and_a_draft(rig, monkeypatch, capsys):
    for name in ("TODO_API_URL", "TODO_API_TOKEN", "BAGITODO_CLI_PIN"):
        monkeypatch.delenv(name, raising=False)
    monkeypatch.setenv("HOME", str(rig.tmp / "home"))
    monkeypatch.setenv("BAGITODO_CACHE", str(rig.tmp / "cli-cache"))
    monkeypatch.setenv("TODO_LOGIN_FILE", str(rig.tmp / "login.json"))
    monkeypatch.setenv("FAKE_FAILING", "Core.Sorts")
    assert rig.run(fake_todo=False) == alltests.EXIT_RED
    assert rig.results()["results"][rig.first]["entries"] == ["alltests-Core-Sorts (not filed)"]
    assert rig.drafts() == ["alltests-Core-Sorts.md"]
    assert "TODO_API_URL" in capsys.readouterr().out


def test_cases_skipped_inside_a_passing_shard_are_counted_and_a_new_reason_is_named(rig, monkeypatch, capsys):
    listed = rig.repo / "CI" / "expected_skips.json"
    listed.parent.mkdir()
    listed.write_text(json.dumps({"presets": {"macos-debug": {"no shader tools": 1}, "macos-profile": None}}), encoding="utf-8")
    git(rig.repo, "add", "CI/expected_skips.json")
    head = commit(rig.repo, "expected skips")
    monkeypatch.setenv("FAKE_TESTS", "BagiEngineTests.Shard0")
    monkeypatch.setenv("FAKE_CASES", "BagiEngineTests.Shard0=Gpu.Draws,BagiEngineTests.Shard0=Gpu.Loads")
    monkeypatch.setenv("FAKE_SKIPPED", "BagiEngineTests:Gpu.Draws")
    assert rig.run() == alltests.EXIT_GREEN
    result = rig.results()["results"][head]
    assert result["skipped"] == []
    assert result["skippedCases"] == {preset: {"no GPU": 1} for preset in BOTH}
    out = capsys.readouterr().out
    assert "alltests: skipped cases (macos-profile-all): 1" in out
    assert "skips over CI/expected_skips.json (macos-debug-all): new reason 'no GPU' x1" in out
    assert "expected_skips.json (macos-profile-all)" not in out


# alltests.run in a process of its own, as only a new interpreter takes the locale of its environment
CHILD = """
import contextlib, platform, sys
import alltests
alltests.host.leave_background_band = lambda restart=None: None
alltests.host.keep_awake = contextlib.nullcontext
alltests.DEFAULT_PRESETS = {platform.system(): "macos-debug"}
alltests.PROFILE_PRESETS = {platform.system(): "macos-profile"}
sys.exit(alltests.run(sys.argv[1:]))
"""
CP1251 = {"LC_ALL": "ru_RU.CP1251", "PYTHONUTF8": "0", "PYTHONCOERCECLOCALE": "0", "PYTHONIOENCODING": ""}


def test_a_failure_with_text_outside_the_locale_encoding_is_filed(rig, monkeypatch):
    for name, value in CP1251.items():
        monkeypatch.setenv(name, value)
    probe = subprocess.run([sys.executable, "-c", "import locale; print(locale.getpreferredencoding(False))"],
                           capture_output=True, encoding="ascii", check=True)
    if probe.stdout.strip().lower() != "cp1251":
        pytest.skip("this system has no ru_RU.CP1251 locale")
    # A green run, so that the entry lists the commits since it
    rig.run()
    monkeypatch.setenv("FAKE_NON_ASCII", "1")
    monkeypatch.setenv("FAKE_FAILING", "Core.Sorts")
    monkeypatch.setenv("PYTHONPATH", str(Path(alltests.__file__).parent))
    commit(rig.repo, "Изменение")
    fake = f"{sys.executable} {FAKES}"
    command = [sys.executable, "-c", CHILD, "--repo", str(rig.repo), "--work-dir", str(rig.work), "--preset", "macos-debug", "--show-output",
               "--cmake", f"{fake} cmake", "--ctest", f"{fake} ctest", "--todo", f"{fake} todo"]
    # The second run reads the first one's entry back from the CLI
    for _ in range(2):
        done = subprocess.run(command, capture_output=True, encoding="utf-8", errors="replace", check=False)
        assert done.returncode == alltests.EXIT_RED, done.stdout + done.stderr
        assert "not filed" not in done.stdout
    entry = rig.store()["alltests-Core-Sorts"]
    assert entry["version"] == 2
    assert "\ufffd Итог" in entry["body"] and "Изменение" in entry["body"]


@pytest.mark.parametrize("answer", [None, ""])
def test_an_empty_answer_of_the_store_is_a_store_that_cannot_be_used(monkeypatch, answer):
    monkeypatch.setattr(alltests, "todo", lambda context, *args, body=None: subprocess.CompletedProcess(args, 0, stdout=answer, stderr=answer))
    with pytest.raises(alltests.StoreUnavailable):
        alltests.file_entry(SimpleNamespace(area="engine"), "Core.Sorts", "title", "body")
