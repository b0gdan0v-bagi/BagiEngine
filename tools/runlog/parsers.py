"""
Parsers of the files a build and a test run leave behind: the `.ninja_log` of a build folder, `ccache --print-log-stats`, the
JUnit file of `ctest --output-junit` and the output of a gtest shard (tools/runlog/CLAUDE.md), with the skipped cases that
alltests and check_test_count.py count. Pure functions over text, so the tests need no build. Standard library only.
"""

from __future__ import annotations

import ast
import html
import json
import re
from collections import namedtuple
from pathlib import PurePath, PureWindowsPath

# A step whose output is older than the start of the build by more than this was not run by it: the log's mtime is the
# output's own, and a filesystem rounds it.
MTIME_MARGIN_S = 2.0
NINJA_LOG_VERSIONS = ("5", "6", "7")
COMPILE_SUFFIXES = (".o", ".obj", ".pch", ".gch")

# Ninja stores the mtime of an output in the unit of its platform and version: seconds, milliseconds, nanoseconds, or on
# Windows 100 ns ticks. Ninja's TimeStampFromFileTime subtracts 12622770400 s from the FILETIME (seconds since 1601-01-01),
# so tick 0 is 978296800 Unix seconds, not a round date. The magnitudes are far apart, so the unit follows from the value.
TICKS_EPOCH_S = 12622770400 - 11644473600
SECONDS_LIMIT = 10**11
MILLISECONDS_LIMIT = 10**14
TICKS_LIMIT = 10**18

Step = namedtuple("Step", "output duration_ms mtime_s")
_Entry = namedtuple("_Entry", "step command")


def mtime_seconds(value):
    if value < SECONDS_LIMIT:
        return float(value)
    if value < MILLISECONDS_LIMIT:
        return value / 1e3
    if value < TICKS_LIMIT:
        return value / 1e7 + TICKS_EPOCH_S
    return value / 1e9


def parse_ninja_log(text, since_epoch_s=0.0):
    """The steps of a `.ninja_log` (v5 to v7) whose output is not older than `since_epoch_s` minus the margin.

    Columns are `start_ms end_ms mtime output hash`. An output that appears twice keeps its later line; the outputs of one
    command (same start, end and hash: a re-run of CMake writes hundreds) are one step, named by the first of them. An
    unknown header gives nothing: a format this parser does not know is not guessed.
    """
    lines = text.splitlines()
    if not lines or not lines[0].startswith("# ninja log v") or lines[0][len("# ninja log v") :].strip() not in NINJA_LOG_VERSIONS:
        return []
    latest = {}
    for line in lines[1:]:
        columns = line.split("\t")
        if len(columns) < 4:
            continue
        try:
            start, end, mtime = int(columns[0]), int(columns[1]), int(columns[2])
        except ValueError:
            continue
        command = (start, end, columns[4] if len(columns) > 4 else "")
        latest[columns[3]] = _Entry(Step(columns[3], max(end - start, 0), mtime_seconds(mtime)), command)
    floor = since_epoch_s - MTIME_MARGIN_S
    commands = {}
    for entry in latest.values():
        if entry.step.mtime_s >= floor:
            commands.setdefault(entry.command, entry.step)
    return list(commands.values())


def _relative(output, build_dir):
    if build_dir is not None:
        try:
            return PurePath(output).relative_to(build_dir).as_posix()
        except ValueError:
            pass
    return PureWindowsPath(output).as_posix()


def is_compile_step(output):
    return output.lower().endswith(COMPILE_SUFFIXES)


def slowest_steps(steps, limit, link_limit, build_dir=None):
    """`[(path, duration_ms)]`: the `limit` slowest compile steps and the `link_limit` slowest of the others, slowest first.

    The others (libraries, executables, generated files) are the link steps. Paths are relative to `build_dir` when it is
    given and the output is under it, with `/`.
    """
    compiles = [step for step in steps if is_compile_step(step.output)]
    links = [step for step in steps if not is_compile_step(step.output)]
    chosen = sorted(compiles, key=lambda s: s.duration_ms, reverse=True)[:limit]
    chosen += sorted(links, key=lambda s: s.duration_ms, reverse=True)[:link_limit]
    return [(_relative(step.output, build_dir), step.duration_ms) for step in chosen]


def ccache_counts(json_text):
    """`(hits, misses)` from `ccache --print-log-stats --format json`, or None for a text that is not its answer."""
    try:
        stats = json.loads(json_text)
        if not isinstance(stats, dict) or "cache_miss" not in stats:
            return None
        hits = int(stats.get("direct_cache_hit", 0)) + int(stats.get("preprocessed_cache_hit", 0))
        return hits, int(stats["cache_miss"])
    except (ValueError, TypeError):
        return None


# ctest writes a fixed form, so patterns do the work: the XML parser needs pyexpat, which a Homebrew Python can lack
# (`tools/alltests/alltests.py` reads the file the same way).
JUNIT_CASE = re.compile(r"<testcase\b(?P<attributes>[^>]*?)(?:/>|>(?P<content>.*?)</testcase>)", re.S)
JUNIT_ATTRIBUTE = re.compile(r'(\w+)="([^"]*)"')
JUNIT_OUTPUT = re.compile(r"<system-out>(.*?)</system-out>", re.S)
JUNIT_NOT_RUN = {"notrun", "disabled"}
JUNIT_FAILURE_MESSAGE = re.compile(r'<(?:failure|error)\b[^>]*?\bmessage="([^"]*)"')
# What ctest says of a test ended by a signal or an exception; an exit code of its own is `Failed`.
CRASH_MESSAGE = re.compile(r"SEGFAULT|ILLEGAL|NUMERICAL|INTERRUPT|Bus error|Subprocess (?:aborted|killed|terminated)|Exit code 0x|SIG[A-Z]+")
TIMEOUT_MESSAGE = "Timeout"
# ctest cuts a test's output in the middle past `--test-output-size-*` and says so; the cut hides the end of a shard. By
# default it keeps 1 KB of a passing test, a few cases of a gtest shard, and 300 KB of a failed one.
CTEST_OUTPUT_LIMIT_BYTES = 100_000_000
CTEST_OUTPUT_OPTIONS = ("--test-output-size-passed", "--test-output-size-failed")
OUTPUT_CUT_MARK = "This part of the test output was removed"

GTEST_RUNNING = re.compile(r"^\[==========\] Running (\d+) tests? from ", re.M)
GTEST_RUN = re.compile(r"^\[ RUN      \] (\S+?)(?:,.*)?$")
GTEST_RESULT = re.compile(r"^\[ +(OK|FAILED|SKIPPED) +\] (\S+?)(?:,.*?)? \((\d+) ms\)$")
GTEST_SHARD_ENTRY = re.compile(r"^(?P<exe>[A-Za-z0-9_\-]+)\.Shard\d+$")
GTEST_RESULTS = {"OK": "passed", "FAILED": "failed", "SKIPPED": "skipped"}
# The place gtest names before a skip's message, `file:12:` or MSVC's `file(12):`
GTEST_SKIP_PLACE = re.compile(r"(?::\d+|\(\d+\)): Skipped\s*$")
# `python -m unittest -v`. Output of the test itself can push `skipped` to a line of its own, below the header.
UNITTEST_HEADER = re.compile(r"^(?P<method>\w+) \((?P<owner>[\w.]+)\)")
UNITTEST_SKIP = re.compile(r"""(?:^|\.\.\. )skipped (?P<reason>'.*'|".*")$""")
# In a repository: `{"presets": {<configure preset>: {<reason prefix>: <cases>} or null}}`, null a preset not measured
EXPECTED_SKIPS = "CI/expected_skips.json"


def parse_junit(text):
    """The entries of a ctest JUnit file: `{name, seconds, status, message, output}`, `status` one of `passed`, `failed`,
    `skipped`; `message` is ctest's reason for a failure (`Timeout`, `SEGFAULT`, `Failed`, ...), else empty.

    ctest's `fail` (or a `<failure>` / `<error>` element) is `failed`; `notrun`, `disabled` and a `<skipped>` element, which is
    what exit code 77 gives, are `skipped`; the rest ran and passed.
    """
    entries = []
    for match in JUNIT_CASE.finditer(text):
        attributes = {key: html.unescape(value) for key, value in JUNIT_ATTRIBUTE.findall(match["attributes"])}
        content = match["content"] or ""
        output = JUNIT_OUTPUT.search(content)
        message = JUNIT_FAILURE_MESSAGE.search(content)
        if attributes.get("status") == "fail" or "<failure" in content or "<error" in content:
            status = "failed"
        elif attributes.get("status") in JUNIT_NOT_RUN or "<skipped" in content:
            status = "skipped"
        else:
            status = "passed"
        try:
            seconds = float(attributes.get("time", "0"))
        except ValueError:
            seconds = 0.0
        entries.append(
            {
                "name": attributes.get("name", ""),
                "seconds": seconds,
                "status": status,
                "message": html.unescape(message[1]) if message else "",
                "output": html.unescape(output[1]) if output else "",
            }
        )
    return entries


def _gtest_run(output):
    """`(cases, the case still running at the end or None, the number of `[ RUN      ]` lines)`."""
    cases = []
    running = None
    started_count = 0
    for line in output.splitlines():
        started = GTEST_RUN.match(line)
        if started:
            running = started[1]
            started_count += 1
            continue
        done = GTEST_RESULT.match(line)
        if done:
            cases.append((done[2], int(done[3]), GTEST_RESULTS[done[1]]))
            running = None
    return cases, running, started_count


def gtest_running(output):
    """The case that started and has no result; None when there is none or ctest cut the output, which hides the end."""
    return None if OUTPUT_CUT_MARK in output else _gtest_run(output)[1]


def failure_kind(message, output):
    """How a failed ctest entry failed: `timeout`, `crash` or `failed`, from ctest's reason and the test's output.

    A crash also shows as a gtest case that started and has no result (Windows' `abort` is a plain exit code to ctest); an output
    ctest cut proves nothing that way.
    """
    if TIMEOUT_MESSAGE in message:
        return "timeout"
    if CRASH_MESSAGE.search(message) or gtest_running(output) is not None:
        return "crash"
    return "failed"


def cases_not_run(output):
    """The cases a gtest run announced and never started; 0 when the output does not tell."""
    announced = GTEST_RUNNING.search(output)
    if announced is None or OUTPUT_CUT_MARK in output:
        return 0
    return max(int(announced[1]) - _gtest_run(output)[2], 0)


def failure_summary(entries):
    """`{timeout, crash, notrun}` of `parse_junit` entries: the failed entries of each kind and the gtest cases never started."""
    summary = {"timeout": 0, "crash": 0, "notrun": 0}
    for entry in entries:
        if entry["status"] == "failed":
            kind = failure_kind(entry["message"], entry["output"])
            if kind != "failed":
                summary[kind] += 1
        if GTEST_SHARD_ENTRY.match(entry["name"]):
            summary["notrun"] += cases_not_run(entry["output"])
    return summary


def gtest_cases(output):
    """`[(name, ms, result)]` of a gtest run's output, `result` one of `passed`, `failed`, `skipped`.

    A parameterised case prints `Suite/Case.Name/0, where GetParam() = ...`: the name stops at the comma. The summary at the
    end repeats the failed and skipped names without a time, and those lines are not cases. A `[ RUN      ]` line with no
    result after it is a crash or a timeout and is a `failed` case with no time, except in an output ctest cut, where the end
    is missing for another reason.
    """
    cases = _gtest_run(output)[0]
    running = gtest_running(output)
    if running is not None:
        cases.append((running, 0, "failed"))
    return cases


def gtest_blocks(output):
    """`{name: text}` of a gtest run: each case's own lines, from its `[ RUN      ]` line to its result, or to where the output
    goes on without one."""
    blocks = {}
    name, lines = None, []
    for line in output.splitlines():
        started = GTEST_RUN.match(line)
        if started:
            if name is not None:
                blocks[name] = "\n".join(lines)
            name, lines = started[1], []
        if name is None:
            continue
        lines.append(line)
        if GTEST_RESULT.match(line):
            blocks[name] = "\n".join(lines)
            name = None
    if name is not None:
        blocks[name] = "\n".join(lines)
    return blocks


def _gtest_skips(output):
    """`[(case, reason)]`; the reason is the first line of the message, empty when the case's own lines hold none (a skip of
    the whole suite's set-up)."""
    skips = []
    for name, block in gtest_blocks(output).items():
        lines = block.splitlines()
        result = GTEST_RESULT.match(lines[-1])
        if result is None or result[1] != "SKIPPED":
            continue
        place = next((index for index, line in enumerate(lines) if GTEST_SKIP_PLACE.search(line)), None)
        skips.append((name, "" if place is None else " ".join(lines[place + 1 : -1][:1]).strip()))
    return skips


def _unittest_skips(output):
    skips, case = [], ""
    for line in output.splitlines():
        header = UNITTEST_HEADER.match(line)
        if header:
            owner, method = header["owner"], header["method"]
            # Before Python 3.11 the parentheses hold the class without the method
            case = owner if owner.endswith(f".{method}") else f"{owner}.{method}"
        skipped = UNITTEST_SKIP.search(line)
        if skipped:
            try:
                reason = str(ast.literal_eval(skipped["reason"]))
            except (ValueError, SyntaxError):
                reason = skipped["reason"][1:-1]
            skips.append((case, " ".join(reason.splitlines()[:1]).strip()))
    return skips


def skipped_cases(name, output):
    """`[(case, reason)]` of the cases a ctest entry skipped inside itself, which ctest does not tell: gtest cases as
    `<Exe>:<Suite.Case>`, unittest cases of `-v` as `<entry>:<module.Class.test>`."""
    shard = GTEST_SHARD_ENTRY.match(name)
    found = _gtest_skips(output) if shard else _gtest_skips(output) + _unittest_skips(output)
    return [(f"{shard['exe'] if shard else name}:{case}", reason) for case, reason in found]


def skip_counts(skips):
    """`{reason: cases}` of `skipped_cases` results, the most frequent first."""
    counts = {}
    for _, reason in skips:
        counts[reason] = counts.get(reason, 0) + 1
    return dict(sorted(counts.items(), key=lambda item: (-item[1], item[0])))


def expected_skips(text, preset):
    """The `{reason prefix: cases}` of `preset` in the text of `EXPECTED_SKIPS`, or None when it lists nothing for it."""
    try:
        row = json.loads(text)["presets"].get(preset)
        return None if row is None else {prefix: int(count) for prefix, count in row.items()}
    except (ValueError, KeyError, TypeError, AttributeError):
        return None


def _over_expected(counts, expected):
    """What `counts` holds beyond `expected`: a reason no prefix lists, or a prefix with more cases than listed. An empty
    prefix lists only the skips without a reason."""
    new, listed = [], {}
    for reason, count in counts.items():
        prefixes = [prefix for prefix in expected if (reason.startswith(prefix) if prefix else not reason)]
        if prefixes:
            prefix = max(prefixes, key=len)
            listed[prefix] = listed.get(prefix, 0) + count
        else:
            new.append(f"new reason {_quoted(reason)} x{count}")
    more = [f"{_quoted(prefix)} x{count}, listed x{expected[prefix]}" for prefix, count in listed.items() if count > expected[prefix]]
    return new + more


def _quoted(reason):
    return f"'{reason}'" if reason else "(no reason)"


def skip_lines(label, counts, expected):
    """The lines that report the skipped cases of one preset's run: the totals by reason, then, when `expected` is a row of
    `EXPECTED_SKIPS`, what is over it."""
    by_reason = "".join(f"\n  x{count} {_quoted(reason)}" for reason, count in counts.items())
    lines = [f"skipped cases ({label}): {sum(counts.values())}{by_reason}"]
    over = [] if expected is None else _over_expected(counts, expected)
    if over:
        lines.append(f"skips over {EXPECTED_SKIPS} ({label}): " + "; ".join(over))
    return lines


def test_items(preset, entries):
    """The run's items from `parse_junit` entries: `(items, entry count, case count)`.

    A gtest shard entry (`<Exe>.Shard<k>`) is its cases, `<preset>:<Exe>:<Suite.Case>`, because the time and the flakiness of
    a case is what a history can use and a shard name says nothing. Another ctest entry is `<preset>:<name>` with its own
    time. A shard with no case in its output, one that failed with no failed case (a non-zero exit of its own), or one that
    timed out or crashed is an item itself, with the time of the whole shard, so that a failure never goes unrecorded.
    """
    items = []
    cases = 0
    for entry in entries:
        shard = GTEST_SHARD_ENTRY.match(entry["name"])
        found = gtest_cases(entry["output"]) if shard else []
        if found:
            cases += len(found)
            items += [{"name": f"{preset}:{shard['exe']}:{name}", "durationMs": ms, "result": result} for name, ms, result in found]
            if entry["status"] != "failed" or (
                any(result == "failed" for _, _, result in found) and failure_kind(entry["message"], entry["output"]) == "failed"
            ):
                continue
        items.append({"name": f"{preset}:{entry['name']}", "durationMs": round(entry["seconds"] * 1000), "result": entry["status"]})
    return items, len(entries), cases
