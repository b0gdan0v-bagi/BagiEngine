#!/usr/bin/env python3
"""
The guard against a silent drop in the number of tests: counts what a configured and built preset registers and compares each count with
the floor of that preset in `CI/test_count_floor.json`.

    python3 CI/scripts/check_test_count.py --preset macos-debug
    python3 CI/scripts/check_test_count.py --preset <p> --root <dir> --floor <file>

Three counts: the ctest entries of the test preset (its label filter applies), the gtest cases of its executables (the entries are
mostly shards, whose number stays when cases or whole source files go) and the pytest cases collected in each of `PYTEST_SUITES`.
pytest is the one of the interpreter that runs this script, so run it with the venv's Python. A `null` floor never fails.

`--junit <file>`, the `ctest --output-junit` file of a run of that preset with whole outputs, also prints the cases skipped
inside its entries by reason, and names what is over the preset's row of `CI/expected_skips.json`. It never changes the exit code.

Standard library only. Exit code: 0 no count is below its floor, 1 one is, 2 a count could not be taken or the preset has no row.
"""

from __future__ import annotations

import argparse
import json
import re
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "runlog"))

import parsers  # noqa: E402

PYTEST_SUITES = ("tools/control/tests", "tools/todo/tests")
# Only a hang reaches it: each command lists or collects, none runs a test
COMMAND_TIMEOUT_SECONDS = 600
# gtest's listing: `Suite.` (typed and parameterized ones with a `  # TypeParam = ...` tail), then its cases indented by two spaces
SUITE_LINE = re.compile(r"[A-Za-z_][\w/]*\.(\s+#.*)?")
CASE_LINE = re.compile(r"  [\w/]+(\s+#.*)?")
SUMMARY_LINE = re.compile(r"^(?:=+ )?(\d+)(?:/\d+)? tests? collected\b", re.MULTILINE)


class CountError(Exception):
    """A count that cannot be taken; never read as zero tests."""


def output_of(command: list[str], folder: Path, runner) -> str:
    """The stdout of a command that succeeded."""
    name = subprocess.list2cmdline(command)
    try:
        done = runner(command, cwd=folder, check=False, capture_output=True, encoding="utf-8", errors="replace",
                      timeout=COMMAND_TIMEOUT_SECONDS)
    except (OSError, subprocess.TimeoutExpired) as error:
        raise CountError(f"`{name}` did not run: {error}") from error
    if done.returncode != 0:
        tail = "\n".join((done.stdout + done.stderr).strip().splitlines()[-20:])
        raise CountError(f"`{name}` exited with {done.returncode}:\n{tail}")
    return done.stdout


def ctest_tests(preset: str, root: Path, runner) -> list[dict]:
    """The entries `ctest --preset <preset>` would run, as ctest describes them."""
    listing = output_of(["ctest", "--preset", preset, "--show-only=json-v1"], root, runner)
    try:
        tests = json.loads(listing)["tests"]
    except (ValueError, KeyError, TypeError) as error:
        raise CountError(f"ctest did not describe the tests of preset {preset}: {error}") from error
    if not tests:
        raise CountError(f"ctest lists no test for preset {preset}: is it configured and built?")
    return tests


def count_listed_cases(listing: str) -> int:
    """The cases of a `--gtest_list_tests` output. A program may log before the list, so a case counts only under a suite line."""
    count, in_suite = 0, False
    for line in listing.splitlines():
        if SUITE_LINE.fullmatch(line):
            in_suite = True
        elif in_suite and CASE_LINE.fullmatch(line):
            count += 1
        else:
            in_suite = False
    return count


def gtest_cases(tests: list[dict], runner) -> dict[str, int]:
    """Cases per gtest executable, taken from its first shard's entry."""
    counts = {}
    for test in tests:
        name = test.get("name", "")
        if not name.endswith(".Shard0"):
            continue
        executable = name.removesuffix(".Shard0")
        command = test.get("command")
        folder = next((p["value"] for p in test.get("properties", []) if p["name"] == "WORKING_DIRECTORY"), None)
        if not command or folder is None:
            raise CountError(f"ctest names no command or folder for {name}: is {executable} built?")
        # The filter overrides a GTEST_FILTER of the environment, which would narrow the list
        cases = count_listed_cases(output_of([command[0], "--gtest_list_tests", "--gtest_filter=*"], Path(folder), runner))
        if not cases:
            raise CountError(f"{executable} lists no gtest case")
        counts[executable] = cases
    if not counts:
        raise CountError("no entry <Exe>.Shard0: no gtest executable to list (a build with ENGINE_TESTS_PER_CASE is not counted)")
    return counts


def pytest_cases(suite: str, root: Path, runner) -> int:
    output = output_of([sys.executable, "-m", "pytest", "--collect-only", "-q", "-p", "no:cacheprovider", suite], root, runner)
    found = SUMMARY_LINE.findall(output)
    if not found:
        raise CountError(f"pytest did not say how many tests it collected in {suite}")
    return int(found[-1])


def load_row(path: Path, preset: str) -> dict:
    """The floors of `preset`; every count has its key, so a floor that is left out is an error and not a `null`."""
    try:
        presets = json.loads(path.read_text(encoding="utf-8"))["presets"]
        if preset not in presets:
            raise CountError(f"{path} has no row for preset {preset}")
        row = presets[preset]
        floors = [row["ctest_entries"], row["gtest_cases"], *(row["pytest"][suite] for suite in PYTEST_SUITES)]
    except (OSError, ValueError, KeyError, TypeError) as error:
        raise CountError(f"cannot read the floors of preset {preset} in {path}: {error!r}") from error
    if any(floor is not None and not isinstance(floor, int) for floor in floors):
        raise CountError(f"{path}: a floor of preset {preset} is neither a whole number nor null")
    return row


class Report:
    """Prints each count with its floor and keeps what decides the exit code."""

    def __init__(self):
        self.below = False
        self.uncounted = False

    def count(self, what: str, count: int, floor: int | None) -> None:
        if floor is None:
            verdict = "(floor unset)"
        elif count < floor:
            verdict = f"BELOW the floor {floor}"
            self.below = True
        elif count > floor:
            verdict = f"(floor {floor}: raise it to {count})"
        else:
            verdict = f"(floor {floor})"
        print(f"{what}: {count} {verdict}", flush=True)

    def fail(self, what: str, error: CountError) -> None:
        self.uncounted = True
        print(f"{what}: cannot count: {error}", file=sys.stderr, flush=True)

    def exit_code(self) -> int:
        return 2 if self.uncounted else 1 if self.below else 0


def print_skips(junit: Path, preset: str, listed: Path) -> None:
    try:
        entries = parsers.parse_junit(junit.read_text(encoding="utf-8", errors="replace"))
        expected = listed.read_text(encoding="utf-8") if listed.is_file() else ""
    except OSError as error:
        print(f"skipped cases: cannot read: {error}", file=sys.stderr, flush=True)
        return
    counts = parsers.skip_counts(skip for entry in entries for skip in parsers.skipped_cases(entry["name"], entry["output"]))
    print("\n".join(parsers.skip_lines(preset, counts, parsers.expected_skips(expected, preset))), flush=True)


def main(argv: list[str] | None = None, runner=subprocess.run) -> int:
    parser = argparse.ArgumentParser(description="Fail when a configured and built preset registers fewer tests than its floor.")
    parser.add_argument("--preset", required=True, help="the test preset, configured and built")
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[2], help="the engine checkout")
    parser.add_argument("--floor", type=Path, help="the floor file (default: <root>/CI/test_count_floor.json)")
    parser.add_argument("--junit", type=Path, help="the JUnit file of a run of the preset, to count its skipped cases")
    args = parser.parse_args(argv)
    root = args.root.resolve()
    floor_file = args.floor or root / "CI" / "test_count_floor.json"

    try:
        row = load_row(floor_file, args.preset)
    except CountError as error:
        print(f"check_test_count.py: {error}", file=sys.stderr)
        return 2

    # Each count on its own: a run whose floors are still unset has to deliver every number it can
    report = Report()
    try:
        tests = ctest_tests(args.preset, root, runner)
    except CountError as error:
        report.fail("ctest entries", error)
        report.fail("gtest cases", CountError("their executables are known from ctest"))
    else:
        report.count("ctest entries", len(tests), row["ctest_entries"])
        try:
            per_executable = gtest_cases(tests, runner)
        except CountError as error:
            report.fail("gtest cases", error)
        else:
            report.count("gtest cases", sum(per_executable.values()), row["gtest_cases"])
            for executable, cases in per_executable.items():
                print(f"  {executable}: {cases}", flush=True)
    for suite in PYTEST_SUITES:
        try:
            report.count(f"pytest {suite}", pytest_cases(suite, root, runner), row["pytest"][suite])
        except CountError as error:
            report.fail(f"pytest {suite}", error)

    if args.junit:
        print_skips(args.junit, args.preset, root / parsers.EXPECTED_SKIPS)

    if report.below:
        print(f"Tests are missing: find which, or lower the floor in {floor_file} in the commit that removes them.", file=sys.stderr)
    return report.exit_code()


if __name__ == "__main__":
    sys.exit(main())
