#!/usr/bin/env python3
"""
Run a build or ctest as usual and record how it went, for the history of the todo store (tools/runlog/CLAUDE.md).

    python3 tools/runlog/runlog.py build --preset P [--configure] [--fresh] [--clean-first] [--target T ...] [--verbose] [-- cmake build args]
    python3 tools/runlog/runlog.py test (--preset P | --test-dir D) [--deadline S] [-- ctest args]
    python3 tools/runlog/runlog.py build --preset P --save-json FILE        # write the record there, send nothing

The output of cmake or ctest passes through and the exit code is theirs. One `runlog:` line on stderr says what was recorded. A
recording problem (no store settings, no service, a parser that fails) never changes the exit code and never waits.
Standard library only.
"""

from __future__ import annotations

import argparse
import json
import os
import platform
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import freshness  # noqa: E402
import parsers  # noqa: E402
import record  # noqa: E402

SLOWEST_STEPS = 200
LINK_STEPS = 100
INTERRUPTED_EXIT = 130
CCACHE_STATS_TIMEOUT_S = 30
# ctest cuts a passing test's output at 1 KB by default, which leaves a gtest shard with a few of its cases.
CTEST_OUTPUT_LIMIT_BYTES = 100_000_000
CTEST_OUTPUT_OPTIONS = ("--test-output-size-passed", "--test-output-size-failed")
JUNIT_OPTION = "--output-junit"
# Where a failed run leaves its JUnit file, under the build folder
KEPT_JUNIT_NAME = "runlog-failed-junit.xml"
RUN_CTEST = Path(__file__).resolve().parents[2] / "CI" / "scripts" / "run_ctest.py"
STATSLOG_VARIABLE = "CCACHE_STATSLOG"


def split_extra(argv):
    """Arguments after the first `--` go to the child unchanged."""
    if "--" in argv:
        at = argv.index("--")
        return argv[:at], argv[at + 1 :]
    return argv, []


def run_child(args, env):
    """Run a command with the console as stdio; returns `(exit code, interrupted)`.

    The terminal sends Ctrl-C to the child as well, so after a KeyboardInterrupt the child is awaited, not killed.
    """
    try:
        child = subprocess.Popen(args, env=env)
    except OSError as error:
        print(f"runlog: cannot start {args[0]}: {error}", file=sys.stderr)
        return 127, False
    interrupted = False
    while True:
        try:
            code = child.wait()
            break
        except KeyboardInterrupt:
            interrupted = True
    if interrupted and code <= 0:
        code = INTERRUPTED_EXIT
    return code, interrupted


def ccache_stats(statslog, env):
    """`(hits, misses)` of this run, or None when ccache is absent or the stats log is not ours to read."""
    if not shutil.which("ccache"):
        return None
    try:
        if os.path.getsize(statslog) == 0:
            return 0, 0
        done = subprocess.run(
            ["ccache", "--print-log-stats", "--format", "json"],
            env=env,
            stdin=subprocess.DEVNULL,
            stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL,
            text=True,
            timeout=CCACHE_STATS_TIMEOUT_S,
        )
    except (OSError, subprocess.SubprocessError):
        return None
    return parsers.ccache_counts(done.stdout) if done.returncode == 0 else None


def ccache_text(counts):
    if counts is None:
        return "n/a"
    hits, misses = counts
    cacheable = hits + misses
    percent = round(100 * hits / cacheable) if cacheable else 0
    return f"{hits}/{cacheable} ({percent}%)"


def read_ninja_log(build_dir, since):
    try:
        return parsers.parse_ninja_log((build_dir / ".ninja_log").read_text(encoding="utf-8", errors="replace"), since)
    except OSError:
        return []


def build_command(options, extra):
    command = ["cmake", "--build", "--preset", options.preset]
    if options.clean_first:
        command.append("--clean-first")
    if options.target:
        command += ["--target", *options.target]
    if options.verbose:
        command.append("--verbose")
    return command + extra


def requested_build(options, extra):
    """`(targets, clean)` of what `cmake --build` is asked for: no targets is everything, None is nothing but `clean`."""
    own = split_extra(extra)[0]  # after a second `--` come the arguments of the build tool
    targets = list(options.target or [])
    taking = False
    for arg in own:
        if arg in ("--target", "-t"):
            taking = True
        elif arg.startswith("--target="):
            targets.append(arg.partition("=")[2])
            taking = False
        elif arg.startswith("-"):
            taking = False
        elif taking:
            targets.append(arg)
    clean = options.clean_first or "--clean-first" in own or "clean" in targets
    if targets and all(target == "clean" for target in targets):
        return None, clean
    if freshness.ALL_TARGETS in targets:
        return [], clean
    return [target for target in targets if target != "clean"], clean


def finish(run, options, cwd, environ):
    if options.save_json:
        Path(options.save_json).write_text(json.dumps(run, indent=2), encoding="utf-8")
        return f"saved {options.save_json}"
    return record.send(run, cwd, environ=environ)


def report(run, status, note=""):
    print(f"runlog: {run['kind']} {run['result']} in {run['durationMs'] / 1000:.1f}s, record: {status}{note}", file=sys.stderr)


def do_build(options, extra, cwd, environ):
    started = time.time()
    clock = time.monotonic()
    build_dir = cwd / "build" / options.preset
    context = None
    had_steps = False
    try:
        context = record.context(cwd, environ)
        had_steps = bool(read_ninja_log(build_dir, 0.0))
    except Exception as error:  # the recorder never changes the exit code
        print(f"runlog: not recorded ({type(error).__name__}: {error})", file=sys.stderr)
    # Taken before the build: what changes while it runs may not be in the executables
    inputs = None
    try:
        inputs = freshness.inputs_id(cwd)
    except Exception as error:
        print(f"runlog: build inputs not read ({type(error).__name__}: {error})", file=sys.stderr)

    configure_seconds = None
    configure_ok = True
    exit_code = 0
    interrupted = False
    ran_build = False
    build_started = started
    counts = None
    if options.configure or options.fresh or not (build_dir / "CMakeCache.txt").is_file():
        configure = ["cmake", "--preset", options.preset] + (["--fresh"] if options.fresh else [])
        configure_clock = time.monotonic()
        exit_code, interrupted = run_child(configure, environ)
        configure_seconds = time.monotonic() - configure_clock
        configure_ok = exit_code == 0

    if configure_ok:
        ran_build = True
        build_started = time.time()
        child_env = dict(environ)
        statslog = None
        scratch = None
        try:
            if shutil.which("ccache", path=environ.get("PATH")) and STATSLOG_VARIABLE not in environ:
                scratch = tempfile.mkdtemp(prefix="runlog-")
                statslog = os.path.join(scratch, "ccache.log")
                Path(statslog).touch()
                child_env[STATSLOG_VARIABLE] = statslog
        except Exception as error:  # the build runs without statistics
            print(f"runlog: no ccache statistics ({type(error).__name__}: {error})", file=sys.stderr)
            statslog = None
            child_env = dict(environ)
        try:
            exit_code, interrupted = run_child(build_command(options, extra), child_env)
            if statslog:
                counts = ccache_stats(statslog, child_env)
        except Exception as error:
            print(f"runlog: no ccache statistics ({type(error).__name__}: {error})", file=sys.stderr)
        finally:
            if scratch:
                shutil.rmtree(scratch, ignore_errors=True)

    try:
        targets, clean = requested_build(options, extra)
        freshness.write_stamp(build_dir, inputs, ran_build and exit_code == 0 and not interrupted, targets, clean)
    except Exception as error:
        print(f"runlog: build stamp not written ({type(error).__name__}: {error})", file=sys.stderr)

    try:
        if context is not None:
            record_build(options, cwd, environ, context, build_dir, started, time.monotonic() - clock, {
                "mode": "full" if options.clean_first or options.fresh or not had_steps else "incremental",
                "configure_seconds": configure_seconds,
                "ran_build": ran_build,
                "build_started": build_started,
                "exit_code": exit_code,
                "interrupted": interrupted,
                "counts": counts,
            })
    except Exception as error:
        print(f"runlog: not recorded ({type(error).__name__}: {error})", file=sys.stderr)
    return exit_code


def record_build(options, cwd, environ, context, build_dir, started, seconds, outcome):
    items = []
    configure_text = "none"
    if outcome["configure_seconds"] is not None:
        configure_text = f"{outcome['configure_seconds']:.1f}s"
        items.append({"name": f"{options.preset}:configure", "durationMs": round(outcome["configure_seconds"] * 1000), "result": "passed" if outcome["ran_build"] else "failed"})
    steps = []
    if not outcome["ran_build"]:
        result = "interrupted" if outcome["interrupted"] else "error"
    else:
        result = "interrupted" if outcome["interrupted"] else ("passed" if outcome["exit_code"] == 0 else "failed")
        steps = read_ninja_log(build_dir, outcome["build_started"])
        for path, duration in parsers.slowest_steps(steps, SLOWEST_STEPS, LINK_STEPS, build_dir):
            items.append({"name": f"{options.preset}:{path}", "durationMs": duration, "result": "passed"})
    targets = ",".join(options.target) if options.target else "all"
    command = (
        f"build {options.preset} mode={outcome['mode']} steps={len(steps)} configure={configure_text} "
        f"ccache={ccache_text(outcome['counts'])} os={platform.system()} targets={targets}"
    )
    run = record.make_run(
        "build", command, started, seconds, result,
        {"passed": len(steps), "failed": 1 if result == "failed" else 0}, items, context,
    )
    report(run, finish(run, options, cwd, environ))


def has_option(args, option):
    return any(arg == option or arg.startswith(option + "=") for arg in args)


def option_value(args, option):
    for index, arg in enumerate(args):
        if arg == option and index + 1 < len(args):
            return args[index + 1]
        if arg.startswith(option + "="):
            return arg[len(option) + 1 :]
    return None


def test_command(options, extra, junit):
    """The ctest command, behind `run_ctest.py` with `--deadline`; an option the caller gave is not added again."""
    ctest = ["--preset", options.preset] if options.preset else ["--test-dir", options.test_dir]
    if junit is not None and not has_option(extra, JUNIT_OPTION):
        ctest += [JUNIT_OPTION, str(junit)]
    for option in CTEST_OUTPUT_OPTIONS:
        if not has_option(extra, option):
            ctest += [option, str(CTEST_OUTPUT_LIMIT_BYTES)]
    ctest += extra
    if options.deadline is not None:
        return [sys.executable, str(RUN_CTEST), "--deadline", str(options.deadline), "--", *ctest]
    return ["ctest", *ctest]


def test_build_dir(options, cwd):
    """The build folder ctest runs in."""
    if options.test_dir:
        return cwd / options.test_dir
    return cwd / "build" / freshness.build_folder_name(options.preset)


def junit_path(options, extra, junit, cwd):
    """The file ctest writes: the caller's own (ctest takes a relative one from the build folder), else `junit`."""
    given = option_value(extra, JUNIT_OPTION)
    if not given:
        return junit
    return test_build_dir(options, cwd) / given


def read_junit(options, extra, junit, cwd):
    """The ctest entries, or None when the file is missing or unreadable."""
    path = junit_path(options, extra, junit, cwd)
    if path is None:
        return None
    try:
        return parsers.parse_junit(path.read_text(encoding="utf-8", errors="replace"))
    except OSError:
        return None


def keep_junit(options, extra, junit, cwd, failed):
    """The JUnit file a failed run leaves to be read, or None. A copy of an earlier run is removed first, so that the fixed path
    never names another run's failures."""
    kept = test_build_dir(options, cwd) / KEPT_JUNIT_NAME
    kept.unlink(missing_ok=True)
    source = junit_path(options, extra, junit, cwd)
    if not failed or source is None or not source.is_file():
        return None
    if option_value(extra, JUNIT_OPTION):
        return source
    kept.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(source, kept)
    return kept


def do_test(options, extra, cwd, environ):
    started = time.time()
    clock = time.monotonic()
    context = None
    try:
        context = record.context(cwd, environ)
    except Exception as error:  # the recorder never changes the exit code
        print(f"runlog: not recorded ({type(error).__name__}: {error})", file=sys.stderr)
    build_dir = test_build_dir(options, cwd)
    stale = None
    try:
        stale = freshness.stale_reason(build_dir, cwd)
    except Exception as error:
        print(f"runlog: build stamp not read ({type(error).__name__}: {error})", file=sys.stderr)
    scratch = None
    try:
        scratch = Path(tempfile.mkdtemp(prefix="runlog-"))
    except OSError as error:  # ctest still runs, without a JUnit file
        print(f"runlog: junit not read ({type(error).__name__}: {error})", file=sys.stderr)
    junit = scratch / "ctest.xml" if scratch else None
    entries = None
    kept = None
    try:
        exit_code, interrupted = run_child(test_command(options, extra, junit), environ)
        try:
            entries = read_junit(options, extra, junit, cwd)
        except Exception as error:
            print(f"runlog: junit not read ({type(error).__name__}: {error})", file=sys.stderr)
        try:
            kept = keep_junit(options, extra, junit, cwd, exit_code != 0)
        except Exception as error:
            print(f"runlog: junit not kept ({type(error).__name__}: {error})", file=sys.stderr)
    finally:
        if scratch:
            shutil.rmtree(scratch, ignore_errors=True)
    note = f", junit: {kept}" if kept else ""
    if stale:
        print(
            f"runlog: stale executables in {build_dir}: {stale}. No cases are recorded; "
            f"build first: runlog.py build --preset {build_dir.name}",
            file=sys.stderr,
        )
    try:
        if context is not None:
            timing, outcome = (started, time.monotonic() - clock), (exit_code, interrupted)
            record_test(options, cwd, environ, context, timing, outcome, entries, note, stale=bool(stale))
            note = ""
    except Exception as error:
        print(f"runlog: not recorded ({type(error).__name__}: {error})", file=sys.stderr)
    if note:
        print(f"runlog: test failed{note}", file=sys.stderr)
    return exit_code


def record_test(options, cwd, environ, context, timing, outcome, entries, note="", stale=False):
    started, seconds = timing
    exit_code, interrupted = outcome
    name = options.preset or Path(options.test_dir).name
    if stale:  # results of other sources: without items they are not held against the tests of this commit
        items = []
        command = f"test {name} stale=1"
    elif entries is None:
        items = []
        command = f"test {name} junit=missing"
    else:
        items, entry_count, case_count = parsers.test_items(name, entries)
        command = f"test {name} entries={entry_count} cases={case_count}"
        command += "".join(f" {key}={count}" for key, count in parsers.failure_summary(entries).items() if count)
    result = "interrupted" if interrupted else ("passed" if exit_code == 0 else "failed")
    counts = {key: sum(1 for item in items if item["result"] == key) for key in ("passed", "failed", "skipped")}
    run = record.make_run("test", command, started, seconds, result, counts, items, context)
    report(run, finish(run, options, cwd, environ), note)


def make_parser():
    parser = argparse.ArgumentParser(description="Run a build or ctest and record how it went (tools/runlog/CLAUDE.md).")
    commands = parser.add_subparsers(dest="command", required=True)
    build = commands.add_parser("build", help="cmake --preset (when needed) and cmake --build --preset; arguments after -- go to the build")
    build.add_argument("--preset", required=True)
    build.add_argument("--configure", action="store_true", help="run cmake --preset first, even when the folder is configured")
    build.add_argument("--fresh", action="store_true", help="configure with --fresh; the run counts as a full build")
    build.add_argument("--clean-first", action="store_true", help="cmake --build --clean-first; the run counts as a full build")
    build.add_argument("--target", nargs="+", metavar="T")
    build.add_argument("--verbose", action="store_true")
    build.add_argument("--save-json", metavar="FILE", help="write the run record there and send nothing")
    test = commands.add_parser("test", help="ctest with a JUnit file; arguments after -- go to ctest")
    where = test.add_mutually_exclusive_group(required=True)
    where.add_argument("--preset", help="ctest --preset")
    where.add_argument("--test-dir", metavar="D", help="ctest --test-dir")
    test.add_argument("--deadline", type=int, metavar="S", help="run through CI/scripts/run_ctest.py with this deadline in seconds")
    test.add_argument("--save-json", metavar="FILE", help="write the run record there and send nothing")
    return parser


def main(argv=None, environ=None, cwd=None):
    own, extra = split_extra(sys.argv[1:] if argv is None else list(argv))
    options = make_parser().parse_args(own)
    environ = dict(os.environ if environ is None else environ)
    cwd = Path.cwd() if cwd is None else Path(cwd)
    try:
        if options.command == "test":
            return do_test(options, extra, cwd, environ)
        return do_build(options, extra, cwd, environ)
    except KeyboardInterrupt:
        return INTERRUPTED_EXIT


if __name__ == "__main__":
    sys.exit(main())
