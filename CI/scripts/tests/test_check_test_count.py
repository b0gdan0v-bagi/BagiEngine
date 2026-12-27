"""check_test_count.py: no ctest, executable or pytest runs; their answers are injected."""

import json
import subprocess
import sys
from pathlib import Path
from types import SimpleNamespace

import pytest

ENGINE = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ENGINE / "CI" / "scripts"))

import check_test_count  # noqa: E402

CONTROL, TODO = check_test_count.PYTEST_SUITES
# What the fakes below answer: entries, cases of the two executables together, cases of the two suites
COUNTS = {"ctest_entries": 3, "gtest_cases": 6, "pytest": {CONTROL: 40, TODO: 7}}
LISTING = """Running main() from TestMain.cpp
[12:00:00] the engine logs a line, one that ends like a suite.
  and an indented one
BoardTest.
  ACellKeepsItsItem
  DISABLED_Benchmark
Fixtures/MigrationTest.
  Migrates/0  # GetParam() = "a b.xml"
  Migrates/first_one  # GetParam() = 4-byte object <01-00 00-00>
"""


def entry(name: str, executable: str, folder: Path) -> dict:
    return {"name": name, "command": [executable], "properties": [{"name": "WORKING_DIRECTORY", "value": str(folder)}]}


class Fakes:
    """A runner that answers for ctest, for two gtest executables and for pytest."""

    def __init__(self, folder: Path):
        self.tests = [entry("A.Shard0", "bin/A", folder / "build"), entry("B.Shard0", "bin/B", folder / "build"),
                      {"name": "Hygiene", "command": ["python3"]}]
        self.listings = {"bin/A": LISTING, "bin/B": "OtherTest.\n  One\n  Two\n"}
        self.collected = {CONTROL: "40 tests collected in 1.00s\n", TODO: "a.py::test_one\n\n7 tests collected in 0.01s\n"}
        self.codes = {}
        self.folders = {}

    def run(self, command, cwd, **_kwargs):
        if command[0] == "ctest":
            key, out = "ctest", json.dumps({"tests": self.tests})
        elif "--gtest_list_tests" in command:
            key, out = command[0], self.listings[command[0]]
        else:
            key = command[-1]
            out = self.collected[key]
        self.folders[key] = cwd
        return SimpleNamespace(returncode=self.codes.get(key, 0), stdout=out, stderr="")


def floor_file(folder: Path, row: dict) -> Path:
    path = folder / "floor.json"
    path.write_text(json.dumps({"presets": {"p": row}}))
    return path


def check(folder: Path, row: dict = COUNTS, fakes: Fakes | None = None, preset: str = "p") -> int:
    fakes = fakes or Fakes(folder)
    return check_test_count.main(["--preset", preset, "--root", str(folder), "--floor", str(floor_file(folder, row))], fakes.run)


def test_counts_equal_to_their_floors_pass(tmp_path, capsys):
    fakes = Fakes(tmp_path)

    assert check(tmp_path, fakes=fakes) == 0

    out = capsys.readouterr().out
    assert "ctest entries: 3 (floor 3)" in out and "gtest cases: 6 (floor 6)" in out
    assert f"pytest {CONTROL}: 40 (floor 40)" in out and f"pytest {TODO}: 7 (floor 7)" in out
    # the listing runs where the entry runs: the executables find their data from there
    assert fakes.folders["bin/A"] == tmp_path / "build"


def test_a_count_above_its_floor_passes_and_asks_to_raise_it(tmp_path, capsys):
    assert check(tmp_path, {**COUNTS, "gtest_cases": 5}) == 0

    assert "gtest cases: 6 (floor 5: raise it to 6)" in capsys.readouterr().out


@pytest.mark.parametrize(("row", "named"), [
    ({**COUNTS, "ctest_entries": 4}, "ctest entries: 3 BELOW the floor 4"),
    ({**COUNTS, "gtest_cases": 7}, "gtest cases: 6 BELOW the floor 7"),
    ({**COUNTS, "pytest": {CONTROL: 40, TODO: 8}}, f"pytest {TODO}: 7 BELOW the floor 8"),
])
def test_a_count_below_its_floor_fails_and_is_named(tmp_path, capsys, row, named):
    assert check(tmp_path, row) == 1

    assert named in capsys.readouterr().out


def test_a_null_floor_passes_and_prints_the_number(tmp_path, capsys):
    row = {"ctest_entries": None, "gtest_cases": None, "pytest": {CONTROL: None, TODO: None}}

    assert check(tmp_path, row) == 0

    out = capsys.readouterr().out
    assert "ctest entries: 3 (floor unset)" in out and f"pytest {CONTROL}: 40 (floor unset)" in out


@pytest.mark.parametrize(("row", "preset"), [
    (COUNTS, "another"),
    ({**COUNTS, "pytest": {CONTROL: 40}}, "p"),
    ({"gtest_cases": 6, "pytest": COUNTS["pytest"]}, "p"),
    ({**COUNTS, "gtest_cases": "6"}, "p"),
])
def test_a_floor_that_is_not_there_is_not_passed(tmp_path, row, preset):
    assert check(tmp_path, row, preset=preset) == 2


@pytest.mark.parametrize("failing", ["ctest", "bin/B", CONTROL])
def test_a_command_that_fails_cannot_count(tmp_path, capsys, failing):
    fakes = Fakes(tmp_path)
    fakes.codes[failing] = 2

    assert check(tmp_path, fakes=fakes) == 2

    captured = capsys.readouterr()
    assert "cannot count" in captured.err
    # the other counts are still delivered
    assert f"pytest {TODO}: 7" in captured.out


def test_an_executable_that_lists_nothing_cannot_count(tmp_path, capsys):
    fakes = Fakes(tmp_path)
    fakes.listings["bin/B"] = "[12:00:00] nothing to list\n"

    assert check(tmp_path, {**COUNTS, "gtest_cases": None}, fakes) == 2

    assert "B lists no gtest case" in capsys.readouterr().err


def test_an_executable_that_does_not_start_cannot_count(tmp_path):
    fakes = Fakes(tmp_path)

    def run(command, cwd, **kwargs):
        if command[0] == "bin/A":
            raise FileNotFoundError(command[0])
        return fakes.run(command, cwd, **kwargs)

    floors = floor_file(tmp_path, COUNTS)
    assert check_test_count.main(["--preset", "p", "--root", str(tmp_path), "--floor", str(floors)], run) == 2


def test_the_listing_counts_cases_under_suites_and_skips_log_lines():
    assert check_test_count.count_listed_cases(LISTING) == 4


@pytest.mark.parametrize(("code", "collected"), [
    (0, ""),
    (2, "39 tests collected, 1 error in 1.00s\n"),
])
def test_a_collection_that_did_not_finish_cannot_count(tmp_path, code, collected):
    fakes = Fakes(tmp_path)
    fakes.codes[CONTROL] = code
    fakes.collected[CONTROL] = collected

    assert check(tmp_path, fakes=fakes) == 2


def test_junit_prints_the_skipped_cases_and_leaves_the_exit_code(tmp_path, capsys):
    (tmp_path / "CI").mkdir()
    (tmp_path / "CI" / "expected_skips.json").write_text(json.dumps({"presets": {"p": {}}}), encoding="utf-8")
    junit = tmp_path / "ctest.xml"
    junit.write_text('<testsuite><testcase name="A.Shard0" status="run"><system-out>[ RUN      ] Gpu.Draws\n'
                     "/src/Gpu.cpp:4: Skipped\nno GPU\n\n[  SKIPPED ] Gpu.Draws (0 ms)\n</system-out></testcase></testsuite>", encoding="utf-8")
    args = ["--preset", "p", "--root", str(tmp_path), "--floor", str(floor_file(tmp_path, COUNTS)), "--junit", str(junit)]

    assert check_test_count.main(args, Fakes(tmp_path).run) == 0

    out = capsys.readouterr().out
    assert "skipped cases (p): 1" in out and "new reason 'no GPU' x1" in out
