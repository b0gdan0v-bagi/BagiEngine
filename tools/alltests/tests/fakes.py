"""Stand-ins for cmake, ctest and the todo CLI, run as programs by alltests.py (`python3 fakes.py <tool> ...`).

A name of the variables that list names (all but the store's) written `<name>@<preset>` holds for that preset only (the configure
preset for a step, the test preset for a test).

A test `<Exe>.Shard<k>` with cases in FAKE_CASES (`<Exe>.Shard<k>=<Suite.Case>` for each) writes gtest output; a case is then named
`<Exe>:<Suite.Case>` in the other variables. The shard's own name there fails it with every case passing, as a crash at exit does.

The environment steers them: FAKE_CALLS (a file every call appends its arguments to, one JSON list per line), FAKE_FAIL_STEP
(`configure` or `build`: cmake fails there), FAKE_TESTS (the test names), FAKE_FAILING (fail in both runs), FAKE_FLAKY (fail only
in the first run), FAKE_LATE (cases that fail only in the second run), FAKE_CRASH and FAKE_TIMEOUT (a test or a case that
ends its process, or runs out of time, in the first run; a shard's own name there does so after its cases),
FAKE_SKIPPED (skip, as exit 77 does), FAKE_SKIPPED_AGAIN (skip in the second run only), FAKE_SMOKE (labelled `smoke`), FAKE_STORE (the JSON file the fake todo CLI
keeps its entries in), FAKE_TODO_DOWN (set: the todo CLI cannot use its store), FAKE_TODO_REFUSED (entry ids whose write the store
refuses), FAKE_NON_ASCII (set: the output of a failing test holds NON_ASCII_NOTE)."""

import json
import os
import sys
from html import escape
from pathlib import Path

CTEST_FAILED_EXIT = 8
STORE_REFUSED_EXIT = 2
# A replacement character, which cp1251 lacks, and a letter whose UTF-8 form holds a byte that cp1251 cannot decode
NON_ASCII_NOTE = "\ufffd Итог"


def names(variable: str, preset: str = "") -> list[str]:
    """The names of `variable` that hold for `preset`."""
    items = (item.partition("@") for item in os.environ.get(variable, "").split(","))
    return [name for name, _, only in items if name and only in ("", preset)]


def record(tool: str, args: list[str]) -> None:
    with open(os.environ["FAKE_CALLS"], "a", encoding="utf-8") as stream:
        stream.write(json.dumps([tool, os.getcwd(), *args]) + "\n")


def cmake(args: list[str]) -> int:
    step = "build" if "--build" in args else "configure"
    if step in names("FAKE_FAIL_STEP", option(args, "--preset")):
        print(f"src/Broken.cpp:12: error: {step} broke")
        return 1
    return 0


def gtest_shard(shard: str, cases: list[str], failing: set, ending: dict, skipped: set, run: str) -> tuple[str, str, str]:
    """`(ctest's status, its failure message, the output)` of a shard."""
    exe = shard.partition(".")[0]
    message = "Failed" if shard in failing else ""
    lines = [f"[==========] Running {len(cases)} tests from 1 test suite."]
    for case in cases:
        name = f"{exe}:{case}"
        lines.append(f"[ RUN      ] {case}")
        if name in ending:
            lines.append(f"{case} never returns ({run})")
            message = ending[name]
            break
        if name in skipped:
            lines += ["/src/Test.cpp:7: Skipped", "no GPU", "", f"[  SKIPPED ] {case} (0 ms)"]
        elif name in failing:
            lines += [f"Expected: {case} ({run})", f"[  FAILED  ] {case} (1 ms)"]
            message = message or "Failed"
        else:
            lines.append(f"[       OK ] {case} (1 ms)")
    else:
        message = ending.get(shard, message)
    return "fail" if message else "run", message, "\n".join(lines) + "\n"


def ctest(args: list[str]) -> int:
    junit = Path(args[args.index("--output-junit") + 1])
    rerun = "--rerun-failed" in args
    preset = option(args, "--preset")
    always, once, late = (set(names(variable, preset)) for variable in ("FAKE_FAILING", "FAKE_FLAKY", "FAKE_LATE"))
    ends = {**dict.fromkeys(names("FAKE_CRASH", preset), "SEGFAULT"), **dict.fromkeys(names("FAKE_TIMEOUT", preset), "Timeout")}
    failing = always | late if rerun else always | once
    ending = {} if rerun else ends
    skipped = set(names("FAKE_SKIPPED", preset)) | (set(names("FAKE_SKIPPED_AGAIN", preset)) if rerun else set())
    shards = {}
    for item in names("FAKE_CASES", preset):
        shard, _, case = item.partition("=")
        shards.setdefault(shard, []).append(case)
    tests = names("FAKE_TESTS", preset)
    if rerun:
        first = always | once | set(ends)
        tests = [name for name in tests
                 if name in first or any(f"{name.partition('.')[0]}:{case}" in first for case in shards.get(name, []))]
    cases, failed = [], False
    for name in tests:
        labels = '<properties><property name="cmake_labels" value="smoke"/></properties>' if name in names("FAKE_SMOKE") else "<properties/>"
        if name in skipped:
            cases.append(f'<testcase name="{escape(name)}" status="notrun"><skipped message="SKIP_RETURN_CODE=77"/>{labels}'
                         f'<system-out>no executable</system-out></testcase>')
            continue
        run = "rerun" if rerun else "first run"
        if name in shards:
            status, message, output = gtest_shard(name, shards[name], failing, ending, skipped, run)
        elif name in ending:
            status, message, output = "fail", ending[name], f"{name} never returns ({run})\n"
        elif name in failing:
            note = NON_ASCII_NOTE + "\n" if os.environ.get("FAKE_NON_ASCII") else ""
            sys.stdout.buffer.write(note.encode("utf-8"))
            status, message, output = "fail", "Failed", f"[ RUN      ] {name}\nExpected: 1\n  Actual: 2 ({run})\n{note}[  FAILED  ] {name} (1 ms)\n"
        else:
            status, message, output = "run", "", "ok"
        failed = failed or status == "fail"
        failure = f'<failure message="{message}"/>' if message else ""
        cases.append(f'<testcase name="{escape(name)}" status="{status}">{failure}<system-out>{escape(output)}</system-out></testcase>')
    junit.write_text(f'<?xml version="1.0"?>\n<testsuite tests="{len(tests)}">{"".join(cases)}</testsuite>\n', encoding="utf-8")
    return CTEST_FAILED_EXIT if failed else 0


def option(args: list[str], name: str) -> str | None:
    return args[args.index(name) + 1] if name in args else None


def todo(args: list[str]) -> int:
    if args[:1] == ["--actor"]:
        args = args[2:]
    command, entry, rest = args[0], args[1], args[2:]
    # As the real CLI does, whatever the locale says
    for stream in (sys.stdin, sys.stdout, sys.stderr):
        stream.reconfigure(encoding="utf-8")
    if os.environ.get("FAKE_TODO_DOWN"):
        print("todo loader: the service did not answer; running the last copy", file=sys.stderr)
        print("todo: the todo service does not answer", file=sys.stderr)
        return 1
    if command in ("add", "edit") and entry in names("FAKE_TODO_REFUSED"):
        print(f"todo: PUT /entries/{entry}: HTTP 409: refused", file=sys.stderr)
        return STORE_REFUSED_EXIT
    store_file = Path(os.environ["FAKE_STORE"])
    store = json.loads(store_file.read_text(encoding="utf-8")) if store_file.is_file() else {}
    if command == "show":
        if entry not in store:
            print(f"404: no entry {entry}", file=sys.stderr)
            return STORE_REFUSED_EXIT
        print(json.dumps({"id": entry, **store[entry]}, ensure_ascii=False))
        return 0
    if command == "add":
        if entry in store:
            print(f"409: {entry} exists", file=sys.stderr)
            return STORE_REFUSED_EXIT
        store[entry] = {"area": option(rest, "--area"), "title": option(rest, "--title"), "status": "open", "version": 1, "body": sys.stdin.read()}
    elif command == "edit":
        expected = option(rest, "--expected-version")
        if entry not in store or (expected and int(expected) != store[entry]["version"]):
            print(f"409: stale {entry}", file=sys.stderr)
            return STORE_REFUSED_EXIT
        store[entry]["body"] = sys.stdin.read()
        store[entry]["title"] = option(rest, "--title") or store[entry]["title"]
        store[entry]["status"] = option(rest, "--status") or store[entry]["status"]
        store[entry]["version"] += 1
    else:
        print(f"the fake knows no {command}", file=sys.stderr)
        return 1
    store_file.write_text(json.dumps(store), encoding="utf-8")
    return 0


if __name__ == "__main__":
    tool, arguments = sys.argv[1], sys.argv[2:]
    record(tool, arguments)
    sys.exit({"cmake": cmake, "ctest": ctest, "todo": todo}[tool](arguments))
