#!/usr/bin/env python3
"""Plays one scenario on two versions of an app and compares what the calls answered (tools/control/CLAUDE.md, "Equivalence of two versions").

    python3 tools/control/bagi_equivalence.py <exe> <scenario.jsonl> --b-setup swap.jsonl
    python3 tools/control/bagi_equivalence.py --preset macos-debug --app BagiDemo <scenario.jsonl> --b-flag=--content-overlay=DIR

A side is the app started with the header's flags and its own (--a-flag / --b-flag), and its setup (--a-setup / --b-setup): a scenario file whose calls
are played first and not compared. The scenario's expectations are ignored: side A is what side B is held to.
Exit code: 0 every call answered the same, 1 the first difference, a failed side or a Warning or Error in a side's log, 2 a bad file or arguments,
77 skipped (the executable does not exist). Standard library only (through bagi_session.py).
"""

import argparse
import base64
import dataclasses
import json
import math
import sys
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

import scenario
from bagi_control_client import ControlError
from bagi_play import EXIT_FAILED, EXIT_PASSED, EXIT_SKIPPED, EXIT_USAGE, describe_call, launch, step_lines
from bagi_session import CONTENT_OVERLAY_FLAG, AppSession, SessionError
from app_process import DEFAULT_STARTUP_TIMEOUT, preset_executable

import png_diff  # noqa: E402  (after bagi_play, whose imports put tools/shots on sys.path)
from png_reader import PngError, read_png  # noqa: E402

DEFAULT_TOLERANCE = 1e-6
FLOAT_RELATIVE_TOLERANCE = 1e-6  # the rounding of a float field; never more than --tolerance, so that 0 means exact
# Their answer is the same whatever the two versions do, so a scenario of nothing else compares nothing
SILENT_METHODS = ("step", "ping", "quit")
SCENE_METHOD_PREFIX = "scene_"
BATCH_METHOD = "batch"
VALUE_SHOWN = 200  # characters of a value in a difference
SIDE_NAMES = ("A", "B")


@dataclass
class Call:
    """A call of a scenario or a setup with the line of its file."""

    step: scenario.Step
    line: int


@dataclass
class Side:
    name: str
    flags: list[str] = field(default_factory=list)
    setup_path: Path | None = None
    setup: list[Call] = field(default_factory=list)


@dataclass
class Answer:
    result: Any = None
    error: str | None = None  # the code alone: a message may name an id or a path of one run


@dataclass
class SideRun:
    """`failures` is why the side cannot be trusted; `answers` are those of the scenario's calls, up to a lost app."""

    answers: list[Answer] = field(default_factory=list)
    failures: list[str] = field(default_factory=list)


@dataclass
class Difference:
    pointer: str
    a: str
    b: str


def play_side(side: Side, exe: Path, header: scenario.Header, path: Path, calls: list[Call], startup_timeout: float) -> SideRun:
    """Starts the app as the side says, plays its setup and then the scenario, and quits it."""
    run = SideRun()
    session = AppSession()
    try:
        try:
            # The side's flags go first: the engine takes the first form of a repeated flag
            description = launch(session, exe, dataclasses.replace(header, flags=[*side.flags, *header.flags]), startup_timeout)
        except SessionError as error:
            run.failures.append(f"the app did not start: {error}")
            return run
        if description.get("app") != header.app:
            run.failures.append(f"the app that started is {description.get('app')!r}, the scenario names {header.app!r}")
            return run
        _play_calls(session, side, path, calls, run)
        try:
            answer = session.quit()
            exit_code = answer.get("exitCode", 0)
            if "killedAfter" in answer:
                run.failures.append(session.finished_app.exit_report())
            elif exit_code != 0:
                run.failures.append(f"the app exited with code {exit_code}")
            run.failures.extend(f"log: {line}" for line in session.log_problems())
        except SessionError as error:
            run.failures.append(str(error))
    finally:
        session.close()
    return run


def _play_calls(session: AppSession, side: Side, path: Path, calls: list[Call], run: SideRun) -> None:
    for call in side.setup:
        try:
            session.call(call.step.method, call.step.params)
        except (ControlError, SessionError) as error:
            run.failures.append(f"setup {side.setup_path}:{call.line}  {describe_call(call.step)}: {error}")
            return
    for call in calls:
        try:
            run.answers.append(Answer(result=session.call(call.step.method, call.step.params)))
        except ControlError as error:
            run.answers.append(Answer(error=error.code))
        except SessionError as error:
            run.failures.append(f"{path}:{call.line}  {describe_call(call.step)}: {error}")
            return


def comparable(method: str, params: dict[str, Any] | None, result: Any) -> Any:
    """The answer without what belongs to one run: the integer `id` members (runtime ids) of a `scene_*` answer, also inside a `batch`."""
    if method.startswith(SCENE_METHOD_PREFIX):
        return _without_ids(result)
    if method != BATCH_METHOD or not isinstance(result, dict):
        return result
    entries = []
    for call, entry in zip((params or {}).get("calls", []), result.get("results", [])):
        if "result" in entry:
            entry = {**entry, "result": comparable(call.get("method", ""), call.get("params"), entry["result"])}
        entries.append(entry)
    return {**result, "results": entries}


def _without_ids(value: Any) -> Any:
    if isinstance(value, dict):
        return {key: _without_ids(member) for key, member in value.items() if not (key == "id" and isinstance(member, int) and _is_number(member))}
    if isinstance(value, list):
        return [_without_ids(element) for element in value]
    return value


def first_difference(a: Any, b: Any, tolerance: float, ignored: set[str], pointer: str = "") -> Difference | None:
    """The first place, in the order of sorted keys, where `b` is not `a`. Numbers may differ by `tolerance`; a bool is not a number."""
    if pointer in ignored:
        return None
    if isinstance(a, dict) and isinstance(b, dict):
        for key in sorted(a.keys() | b.keys()):
            below = f"{pointer}/{key.replace('~', '~0').replace('/', '~1')}"
            left, right = a.get(key, scenario.ABSENT), b.get(key, scenario.ABSENT)
            if key == scenario.SCREENSHOT_PICTURE_KEY and isinstance(left, str) and isinstance(right, str):
                found = None if below in ignored else _picture_difference(left, right, below)
            else:
                found = first_difference(left, right, tolerance, ignored, below)
            if found is not None:
                return found
        return None
    if isinstance(a, list) and isinstance(b, list):
        for index in range(max(len(a), len(b))):
            left = a[index] if index < len(a) else scenario.ABSENT
            right = b[index] if index < len(b) else scenario.ABSENT
            found = first_difference(left, right, tolerance, ignored, f"{pointer}/{index}")
            if found is not None:
                return found
        return None
    if _is_number(a) and _is_number(b):
        if isinstance(a, int) and isinstance(b, int):
            equal = abs(a - b) <= tolerance
        else:
            equal = math.isclose(a, b, rel_tol=min(tolerance, FLOAT_RELATIVE_TOLERANCE), abs_tol=tolerance)
    else:
        equal = scenario.same(a, b)
    return None if equal else Difference(pointer, _shown(a), _shown(b))


def _is_number(value: Any) -> bool:
    return isinstance(value, (int, float)) and not isinstance(value, bool)


def _picture_difference(a: str, b: str, pointer: str) -> Difference | None:
    """The pixels of two `png_base64` members; the same picture may be encoded in two ways."""
    if a == b:
        return None
    try:
        first, second = read_png(base64.b64decode(a)), read_png(base64.b64decode(b))
        found = png_diff.image_diff(first, second)
    except (PngError, ValueError) as error:
        return Difference(pointer, "a picture", f"cannot be compared: {error}")
    if found.scaled:
        return Difference(pointer, f"{first.width}x{first.height}", f"{second.width}x{second.height}")
    comparison = found.comparison
    if comparison.changed == 0:
        return None
    box = list(comparison.bbox) if comparison.bbox else None
    return Difference(pointer, "the picture", f"{comparison.changed} of {comparison.total} px differ, box {box}")


def _shown(value: Any) -> str:
    text = repr(value) if value is scenario.ABSENT else json.dumps(value, ensure_ascii=False)
    return text if len(text) <= VALUE_SHOWN else text[:VALUE_SHOWN] + "..."


def answer_difference(step: scenario.Step, a: Answer, b: Answer, tolerance: float, ignored: set[str]) -> Difference | None:
    if a.error is not None or b.error is not None:
        if a.error == b.error:
            return None
        texts = [f"error {answer.error}" if answer.error is not None else _shown(answer.result) for answer in (a, b)]
        return Difference("", *texts)
    return first_difference(comparable(step.method, step.params, a.result), comparable(step.method, step.params, b.result), tolerance, ignored)


def read_calls(path: Path) -> tuple[scenario.Header, list[Call]]:
    """A scenario file as its header and its calls; raises what reading and parsing raise."""
    text = path.read_text(encoding="utf-8")
    header, steps = scenario.parse(text, str(path))
    return header, [Call(step, line) for step, line in zip(steps, step_lines(text))]


def _absolute_overlay(flag: str) -> str:
    """`--content-overlay=` from the caller's folder: the app runs in its own one, and an overlay it makes there is empty, so the sides would be equal."""
    if not flag.startswith(CONTENT_OVERLAY_FLAG):
        return flag
    folder = Path(flag[len(CONTENT_OVERLAY_FLAG) :]).expanduser()
    if not folder.is_dir():
        raise ValueError(f"the content overlay {folder} is not a folder")
    return CONTENT_OVERLAY_FLAG + str(folder.resolve())


def make_side(name: str, flags: list[str], setup_path: Path | None, header: scenario.Header) -> Side:
    side = Side(name, [_absolute_overlay(flag) for flag in flags], setup_path)
    if setup_path is None:
        return side
    setup_header, side.setup = read_calls(setup_path)
    if setup_header.app != header.app:
        raise ValueError(f"the setup {setup_path} is of the app {setup_header.app!r}, the scenario of {header.app!r}")
    unused = [flag for flag in setup_header.flags if flag not in header.flags and flag not in flags]
    if unused:
        raise ValueError(f"the header flags of a setup are not used, and {setup_path} has {' '.join(unused)}: give them with --{name.lower()}-flag")
    return side


def parse_arguments(argv: list[str] | None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("paths", nargs="+", metavar="[exe] scenario", help="the app executable (unless --preset and --app name it) and the scenario file")
    parser.add_argument("--preset", help="the CMake preset that built the app: the executable is build/<preset>/bin/<app>")
    parser.add_argument("--app", help="the executable name for --preset, e.g. BagiDemo")
    parser.add_argument("--root", type=Path, help="the repository whose build/ folder --preset means (default: the one holding these tools)")
    for name in SIDE_NAMES:
        parser.add_argument(f"--{name.lower()}-setup", type=Path, metavar="FILE", help=f"a scenario file whose calls side {name} plays first")
        parser.add_argument(f"--{name.lower()}-flag", action="append", default=[], metavar="=X", help=f"a start flag of side {name} alone, as --{name.lower()}-flag=--flag; may repeat")
    parser.add_argument("--tolerance", type=float, default=DEFAULT_TOLERANCE, help="how far two numbers may differ (default %(default)s; 0 is exact)")
    parser.add_argument("--ignore", action="append", default=[], metavar="POINTER", help="a JSON pointer into every answer that is not compared; may repeat")
    parser.add_argument("--timeout", type=float, default=DEFAULT_STARTUP_TIMEOUT, help="seconds to wait for the control API after a start")
    args = parser.parse_args(argv)

    by_preset = args.preset is not None or args.app is not None
    if by_preset and (args.preset is None or args.app is None):
        parser.error("--preset and --app go together")
    if len(args.paths) != (1 if by_preset else 2):
        parser.error("give the scenario file after the executable, or after --preset and --app (the executable is then not given)")
    if not (math.isfinite(args.tolerance) and args.tolerance >= 0):
        parser.error("--tolerance is a number of 0 or more")
    for pointer in args.ignore:
        try:
            scenario.check_pointer(pointer)
        except ValueError as error:
            parser.error(str(error))
        if not pointer:
            parser.error("--ignore of the empty pointer would compare nothing")
    args.scenario = Path(args.paths[-1])
    args.exe = preset_executable(args.preset, args.app, args.root) if by_preset else Path(args.paths[0])
    return args


def main(argv: list[str] | None = None) -> int:
    args = parse_arguments(argv)
    try:
        header, calls = read_calls(args.scenario)
        sides = [make_side("A", args.a_flag, args.a_setup, header), make_side("B", args.b_flag, args.b_setup, header)]
    except (OSError, UnicodeDecodeError) as error:
        print(f"ERROR cannot read a scenario file: {error}")
        return EXIT_USAGE
    except (scenario.ScenarioError, ValueError) as error:
        print(f"ERROR {error}")
        return EXIT_USAGE
    compared = [index for index, call in enumerate(calls) if call.step.method not in SILENT_METHODS]
    if not compared:
        print(f"ERROR {args.scenario} has no call whose answer can differ (only {', '.join(SILENT_METHODS)}), so there is nothing to compare")
        return EXIT_USAGE
    if not args.exe.is_file():
        print(f"SKIPPED: {args.exe} does not exist")
        return EXIT_SKIPPED

    exe = args.exe.resolve()  # the app runs in its own folder
    runs = [play_side(side, exe, header, args.scenario, calls, args.timeout) for side in sides]
    failed = False
    for side, run in zip(sides, runs):
        for failure in run.failures:
            print(f"FAILED side {side.name}: {failure}")
            failed = True

    ignored = set(args.ignore)
    for call, a, b in zip(calls, runs[0].answers, runs[1].answers):
        difference = answer_difference(call.step, a, b, args.tolerance, ignored)
        if difference is not None:
            print(f"DIFFERENT {args.scenario}:{call.line}  {describe_call(call.step)}")
            print(f"  at {difference.pointer or '(the whole answer)'}\n  A: {difference.a}\n  B: {difference.b}")
            return EXIT_FAILED
    if failed:
        return EXIT_FAILED

    refused = sum(runs[0].answers[index].error is not None for index in compared)
    if refused == len(compared):
        print(f"FAILED {args.scenario}: every call that could differ was refused on both sides, so nothing was compared")
        return EXIT_FAILED
    detail = f" ({refused} of them refused alike)" if refused else ""
    print(f"PASSED {args.scenario}: {len(compared)} answers are the same{detail}")
    return EXIT_PASSED


if __name__ == "__main__":
    sys.exit(main())
