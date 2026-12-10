#!/usr/bin/env python3
"""
Run a build or ctest as usual and record how it went, for the history of the todo store (tools/runlog/CLAUDE.md).

    python3 tools/runlog/runlog.py build --preset P [--configure] [--fresh] [--clean-first] [--target T ...] [--verbose] [-- cmake build args]
    python3 tools/runlog/runlog.py build --preset P --save-json FILE        # write the record there, send nothing

The output of cmake passes through and the exit code is cmake's. One `runlog:` line on stderr says what was recorded. A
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

import parsers  # noqa: E402
import record  # noqa: E402

SLOWEST_STEPS = 200
LINK_STEPS = 100
INTERRUPTED_EXIT = 130
CCACHE_STATS_TIMEOUT_S = 30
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


def finish(run, options, cwd, environ):
    if options.save_json:
        Path(options.save_json).write_text(json.dumps(run, indent=2), encoding="utf-8")
        return f"saved {options.save_json}"
    return record.send(run, cwd, environ=environ)


def report(run, status):
    print(f"runlog: {run['kind']} {run['result']} in {run['durationMs'] / 1000:.1f}s, record: {status}", file=sys.stderr)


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
        scratch = tempfile.mkdtemp(prefix="runlog-")
        try:
            if shutil.which("ccache", path=environ.get("PATH")) and STATSLOG_VARIABLE not in environ:
                statslog = os.path.join(scratch, "ccache.log")
                Path(statslog).touch()
                child_env[STATSLOG_VARIABLE] = statslog
            exit_code, interrupted = run_child(build_command(options, extra), child_env)
            if statslog:
                counts = ccache_stats(statslog, child_env)
        except Exception as error:
            print(f"runlog: no ccache statistics ({type(error).__name__}: {error})", file=sys.stderr)
        finally:
            shutil.rmtree(scratch, ignore_errors=True)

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
    return parser


def main(argv=None, environ=None, cwd=None):
    own, extra = split_extra(sys.argv[1:] if argv is None else list(argv))
    options = make_parser().parse_args(own)
    environ = dict(os.environ if environ is None else environ)
    cwd = Path.cwd() if cwd is None else Path(cwd)
    try:
        return do_build(options, extra, cwd, environ)
    except KeyboardInterrupt:
        return INTERRUPTED_EXIT


if __name__ == "__main__":
    sys.exit(main())
