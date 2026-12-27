"""The benchmark runner of the perf skill (`.claude/skills/perf/SKILL.md`). Standard library only.

    python3 <engine>/tools/perf/perf.py [--group perf|tests|all] [--fast] [--only NAME,...] [--repetitions N] [--no-build] [--update-baseline] [--env-file F] [--json FILE]
    python3 <engine>/tools/perf/perf.py --update-baseline --from-report FILE [--env-file F]

Run from the root of a repository whose `.claude/rules/perf-project.md` holds the benchmark set (a fenced JSON block under
"## Benchmark set"; the format is in `tools/perf/CLAUDE.md`). It builds the set's preset and targets (and the own preset of a benchmark that names one), runs each benchmark N times after
its warm-up runs, reads the metrics each run prints, and compares the means with the baseline of this machine in the todo store
(`perf-baseline-<area>-<machine>.md`). A store that cannot be read leaves a plain run with no baseline (said on stderr, in the header and
as `baselineError` of `--json`): every metric is new. Exit code: 0 no regression (also when nothing was compared), 3 a regression, 1 an error
(a failed build, a bad set, any failed or timed-out benchmark; with --update-baseline, a store that cannot be read or written). A benchmark whose command exits with
77 and prints a `skip: <reason>` line (a backend this machine lacks) is skipped: reported, never measured, compared or recorded. So is a benchmark
whose `requires` command (run before the build, for what a build needs: an SDK) exits non-zero.
"""

import argparse
import datetime
import json
import os
import re
import signal
import subprocess
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import perf_baseline  # noqa: E402
import perf_stats  # noqa: E402

RULES_FILE = Path(".claude/rules/perf-project.md")
SET_RE = re.compile(r"^## Benchmark set\s*$.*?```json\n(.*?)\n```", re.DOTALL | re.MULTILINE)
PERF_DIR = Path(__file__).resolve().parent
ENGINE_DIR = PERF_DIR.parents[1]
EXIT_REGRESSION = 3
EXIT_SKIPPED = 77  # the command's own: "this benchmark cannot run here"; it is not a failure
SKIP_PREFIX = "skip:"
DEFAULT_REPETITIONS = 5
DEFAULT_WARMUP = 1
DEFAULT_THRESHOLD_PERCENT = 3.0
DEFAULT_TIMEOUT_SECONDS = 600
REQUIRES_TIMEOUT_SECONDS = 60
# How long a killed benchmark may take to end before its pid is named as stuck and the run goes on: a process in uninterruptible kernel
# sleep (state `UE` on macOS) survives SIGKILL and a wait for it never returns
KILL_WAIT_SECONDS = 10
# A run without --group or --only measures this group: the frames and the engine's code, run after every larger change; slower,
# rarer groups (the time of the tests) name themselves
DEFAULT_GROUP = "perf"
ALL_GROUPS = "all"
DEFAULT_PROFILE_PRESET = "macos-profile"
SOURCES = ("regex", "json", "wall")


class PerfError(Exception):
    pass


class Skipped(Exception):
    """A benchmark that cannot run on this machine (its command exited with 77); the message is the reason."""


def platform_name() -> str:
    """The key of a preset object for the running OS."""
    if sys.platform == "darwin":
        return "macos"
    return "windows" if sys.platform == "win32" else "linux"


def platform_preset(value, where: str, platform: str | None = None) -> str:
    """A preset of the set or of one benchmark: a string, or an object keyed by platform whose entry for this OS is taken (an app measured on more than
    one OS names a preset for each; the baseline is per machine anyway)."""
    platform = platform or platform_name()
    if isinstance(value, str) and value:
        return value
    if isinstance(value, dict) and all(isinstance(key, str) and isinstance(preset, str) and preset for key, preset in value.items()):
        if platform not in value:
            raise PerfError(f"{where} names no preset for {platform} (only {', '.join(sorted(value)) or 'none'})")
        return value[platform]
    raise PerfError(f"{where} must be a preset name or an object of preset names keyed by platform (macos, windows, linux)")


def load_set(rules: Path) -> dict:
    """The benchmark set of the rules file, checked."""
    if not rules.is_file():
        raise PerfError(f"{rules} not found: run from the root of a repository with a benchmark set")
    found = SET_RE.search(rules.read_text(encoding="utf-8"))
    if not found:
        raise PerfError(f"{rules}: no ```json block under '## Benchmark set'")
    try:
        bench_set = json.loads(found.group(1))
    except json.JSONDecodeError as error:
        raise PerfError(f"{rules}: the benchmark set is not JSON: {error}") from error
    for key in ("area", "preset", "benchmarks"):
        if key not in bench_set:
            raise PerfError(f"{rules}: the benchmark set has no '{key}'")
    for key in ("preset", "profilePreset"):
        if key in bench_set:
            bench_set[key] = platform_preset(bench_set[key], f"{rules}: '{key}'")
    names = set()
    for bench in bench_set["benchmarks"]:
        name = bench.get("name", "")
        if not name or name in names:
            raise PerfError(f"{rules}: a benchmark without a name or a repeated name: '{name}'")
        names.add(name)
        if not bench.get("command") or not bench.get("metrics"):
            raise PerfError(f"{rules}: benchmark '{name}' needs 'command' and 'metrics'")
        for metric, spec in bench["metrics"].items():
            if spec.get("source") not in SOURCES:
                raise PerfError(f"{rules}: {name}.{metric}: 'source' must be one of {', '.join(SOURCES)}")
            if spec["source"] == "regex" and "pattern" not in spec or spec["source"] == "json" and "key" not in spec:
                raise PerfError(f"{rules}: {name}.{metric}: a regex metric needs 'pattern', a json metric 'key'")
            if spec.get("better", "lower") not in ("lower", "higher"):
                raise PerfError(f"{rules}: {name}.{metric}: 'better' must be 'lower' or 'higher'")
        for key in ("preset", "profilePreset"):
            if key in bench:
                bench[key] = platform_preset(bench[key], f"{rules}: benchmark '{name}': '{key}'")
        if not isinstance(bench.get("group", DEFAULT_GROUP), str):
            raise PerfError(f"{rules}: benchmark '{name}': 'group' must be a string")
        targets = bench.get("targets", [])
        if not isinstance(targets, list) or not all(isinstance(target, str) for target in targets):
            raise PerfError(f"{rules}: benchmark '{name}': 'targets' must be a list of strings")
        requires = bench.get("requires", [])
        if not isinstance(requires, list) or not all(isinstance(part, str) for part in requires):
            raise PerfError(f"{rules}: benchmark '{name}': 'requires' must be a list of strings")
        if not isinstance(bench.get("cwd", ""), str):
            raise PerfError(f"{rules}: benchmark '{name}': 'cwd' must be a string")
    return bench_set


def preset_of(bench: dict, bench_set: dict) -> str:
    """The build whose `{bin}` the benchmark's command uses: its own `preset` (a benchmark that needs another build, such as the editor's), else the set's."""
    return bench.get("preset", bench_set["preset"])


def trace_preset_of(bench: dict, bench_set: dict) -> str:
    return bench.get("profilePreset", bench_set.get("profilePreset", DEFAULT_PROFILE_PRESET))


def build_plan(benches: list[dict], bench_set: dict) -> dict[str, list[str]]:
    """What to build for the selected benchmarks: preset -> targets (empty: everything). The set's preset only when a benchmark uses it, each
    own preset once with the targets of all the benchmarks that use it."""
    plan: dict[str, list[str]] = {}
    for bench in benches:
        preset = preset_of(bench, bench_set)
        targets = bench.get("targets", bench_set.get("targets", []))
        if preset not in plan:
            plan[preset] = list(targets)
        elif not plan[preset] or not targets:
            plan[preset] = []  # one of them wants every target
        else:
            plan[preset] += [target for target in targets if target not in plan[preset]]
    return plan


def expand(command: list[str], root: Path, preset: str, trace: str = "") -> list[str]:
    """The command with `{bin}` (the preset's executables), `{build}` (the preset's build folder), `{root}`, `{engine}`, `{python}` and `{trace}`
    (the trace file) put in."""
    values = {"bin": str(root / "build" / preset / "bin"), "build": str(root / "build" / preset), "root": str(root), "engine": str(ENGINE_DIR),
              "python": sys.executable, "trace": trace}
    expanded = []
    for part in command:  # not str.format: an argument may hold JSON braces (a control call's params)
        for key, value in values.items():
            part = part.replace("{" + key + "}", value)
        expanded.append(part)
    return expanded


def requirement_failure(command: list[str], root: Path) -> str | None:
    """Runs a `requires` command: None when it exits 0, else why the benchmark cannot run here (the first line of its output, the OS error or the timeout)."""
    try:
        process = subprocess.Popen(command, cwd=root, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, encoding="utf-8", errors="replace", start_new_session=True)
    except OSError as error:
        return f"requires cannot start: {command[0]}: {error.strerror or error}"  # the text of the error names no program on Windows
    try:
        stdout, stderr = process.communicate(timeout=REQUIRES_TIMEOUT_SECONDS)
    except subprocess.TimeoutExpired:
        kill_group(process)
        try:
            process.communicate(timeout=KILL_WAIT_SECONDS)
        except subprocess.TimeoutExpired:  # a process of the group that ignores SIGKILL holds the pipes: not waited for
            for pipe in (process.stdout, process.stderr):
                pipe.close()
        return f"requires timed out after {REQUIRES_TIMEOUT_SECONDS} s"
    except BaseException:  # Ctrl+C
        kill_group(process)
        raise
    if process.returncode == 0:
        return None
    for output in (stdout, stderr):
        for line in output.splitlines():
            if line.strip():
                return line.strip()
    return f"requires exited {process.returncode}"


def check_requirements(benches: list[dict], bench_set: dict, root: Path) -> tuple[list[dict], dict[str, str]]:
    """Splits the selected benchmarks by their `requires` command (what the machine needs before a build can make sense: an SDK): the benchmarks
    that can run, and name -> reason of the ones that cannot, which are skipped like a command's exit 77 and never built. Each distinct command
    runs once. Not a failure: the command only says whether the benchmark can run here."""
    outcomes: dict[tuple[str, ...], str | None] = {}
    runnable, skipped = [], {}
    for bench in benches:
        if not bench.get("requires"):
            runnable.append(bench)
            continue
        command = tuple(expand(bench["requires"], root, preset_of(bench, bench_set)))
        if command not in outcomes:
            outcomes[command] = requirement_failure(list(command), root)
        if outcomes[command] is None:
            runnable.append(bench)
        else:
            skipped[bench["name"]] = outcomes[command]
    return runnable, skipped


def git(root: Path, *args: str) -> str:
    return subprocess.run(["git", "-C", str(root), *args], capture_output=True, text=True, encoding="utf-8", errors="replace").stdout.strip()


def commit_of(root: Path) -> str:
    """The short commit of the repository, `+engine <commit>` when it carries the engine, `-dirty` for uncommitted changes."""
    commit = git(root, "rev-parse", "--short", "HEAD") or "unknown"
    if git(root, "status", "--porcelain", "--untracked-files=no", "--ignore-submodules=all"):
        commit += "-dirty"
    if (root / "engine" / ".git").exists():
        engine = git(root / "engine", "rev-parse", "--short", "HEAD")
        engine_dirty = "-dirty" if git(root / "engine", "status", "--porcelain", "--untracked-files=no") else ""
        commit += f"+engine-{engine}{engine_dirty}"
    return commit


DEFAULT_SOURCE_PATHS = ["src", "tests"]
SOURCE_SUFFIXES = {".h", ".hpp", ".c", ".cpp", ".mm"}
REFLECTION_MARK = re.compile(rb"\b(BE_CLASS|BE_EVENT|BE_REFLECT_FIELD)\b")
SOURCES_STAMP = "perf-configured-sources.txt"


def source_paths(root: Path) -> list[str]:
    """The row `Source paths` of the repository's build rules (the folders the build globs), else src and tests."""
    rules = root / ".claude" / "rules" / "build-project.md"
    if rules.is_file():
        found = re.search(r"^\| Source paths \|[^|]*\| `([^`]+)` \|", rules.read_text(encoding="utf-8"), re.MULTILINE)
        if found:
            return found.group(1).split()
    return DEFAULT_SOURCE_PATHS


def list_sources(root: Path, paths: list[str]) -> list[Path]:
    files = []
    for name in paths:
        folder = root / name
        if folder.is_dir():
            files.extend(path for path in folder.rglob("*") if path.suffix in SOURCE_SUFFIXES and path.is_file())
    return sorted(files)


def needs_configure(root: Path, preset: str, sources: list[Path]) -> bool:
    """Sources are globbed without CONFIGURE_DEPENDS and reflection code is generated only at configure time, so a build folder whose
    configure predates a new, removed or reflected source fails to build (a missing `Generated/*.gen.hpp`) instead of configuring again."""
    folder = root / "build" / preset
    cache = folder / "CMakeCache.txt"
    stamp = folder / SOURCES_STAMP
    if not cache.is_file() or not stamp.is_file():
        return True
    listed = "\n".join(path.relative_to(root).as_posix() for path in sources)
    if stamp.read_text(encoding="utf-8") != listed:
        return True
    configured = cache.stat().st_mtime
    cmake_inputs = [root / "CMakePresets.json", root / "CMakeUserPresets.json", *root.glob("cmake/**/*.cmake")]
    if any(path.is_file() and path.stat().st_mtime > configured for path in cmake_inputs):
        return True
    return any(path.stat().st_mtime > configured and REFLECTION_MARK.search(path.read_bytes()) for path in sources)


def build(root: Path, preset: str, targets: list[str]) -> None:
    sources = list_sources(root, source_paths(root))
    if needs_configure(root, preset, sources):
        done = subprocess.run(["cmake", "--preset", preset], cwd=root, capture_output=True, text=True, encoding="utf-8", errors="replace")
        if done.returncode != 0:
            raise PerfError(f"the configure failed:\n{done.stdout[-3000:]}{done.stderr[-2000:]}")
        (root / "build" / preset / SOURCES_STAMP).write_text("\n".join(path.relative_to(root).as_posix() for path in sources), encoding="utf-8")
    command = ["cmake", "--build", "--preset", preset] + (["--target", *targets] if targets else [])
    done = subprocess.run(command, cwd=root, capture_output=True, text=True, encoding="utf-8", errors="replace")
    if done.returncode != 0:
        raise PerfError(f"the build failed:\n{done.stdout[-3000:]}{done.stderr[-2000:]}")


def read_metrics(bench: dict, stdout: str, wall: float) -> dict[str, float]:
    values = {}
    json_line = None
    for name, spec in bench["metrics"].items():
        if spec["source"] == "wall":
            values[name] = wall
        elif spec["source"] == "regex":
            found = re.search(spec["pattern"], stdout, re.MULTILINE)
            if not found:
                raise PerfError(f"{bench['name']}.{name}: the pattern {spec['pattern']!r} found nothing in the output")
            values[name] = float(found.group(1))
        else:
            if json_line is None:
                lines = [line for line in stdout.splitlines() if line.startswith("{")]
                if not lines:
                    raise PerfError(f"{bench['name']}: no JSON line in the output")
                json_line = json.loads(lines[-1])
            if spec["key"] not in json_line:
                raise PerfError(f"{bench['name']}.{name}: no key '{spec['key']}' in {sorted(json_line)}")
            values[name] = float(json_line[spec["key"]])
    return values


def kill_group(process: subprocess.Popen) -> None:
    """SIGKILL to the whole process group of a benchmark started by `run_command`: the children of a script (the app a `stress_frames.py` started)
    must not outlive it. Windows has no such groups: the tree under the process, which misses the children of one that has already ended."""
    if sys.platform == "win32":
        taskkill = os.path.join(os.environ.get("SystemRoot", r"C:\Windows"), "System32", "taskkill.exe")  # a bare name is looked up in the current folder first
        try:
            subprocess.run([taskkill, "/T", "/F", "/PID", str(process.pid)], stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                           stderr=subprocess.DEVNULL, check=False, timeout=KILL_WAIT_SECONDS)
        except (OSError, subprocess.TimeoutExpired):
            pass
        process.kill()  # for a taskkill that did not do it; nothing for a process that has ended
        return
    try:
        os.killpg(process.pid, signal.SIGKILL)
    except ProcessLookupError:
        pass


def working_folder(bench: dict, root: Path, preset: str) -> Path:
    """Where the benchmark's command runs: its `cwd` with the placeholders put in (relative to the root), else the root. A program that finds its
    data relative to the folder it was built in (the engine's tests take their files from `__FILE__`, relative to `build/<preset>`) names it."""
    if not bench.get("cwd"):
        return root
    folder = root / expand([bench["cwd"]], root, preset)[0]
    if not folder.is_dir():
        raise PerfError(f"{bench['name']}: the working folder {folder} does not exist (is the preset {preset} built?)")
    return folder


def run_command(bench: dict, root: Path, command: list[str], what: str, cwd: Path | None = None) -> subprocess.CompletedProcess:
    """Runs a benchmark's command in a group of its own, within its `timeoutSeconds`. On the timeout the group is killed and waited for at most
    KILL_WAIT_SECONDS; a child that still does not end is named as stuck in the error and left behind, so one benchmark never stops the run.
    The output is the program's own bytes (a test may print binary): a byte that is not UTF-8 is replaced, it never ends the run."""
    timeout = bench.get("timeoutSeconds", DEFAULT_TIMEOUT_SECONDS)
    try:
        process = subprocess.Popen(command, cwd=cwd or root, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, encoding="utf-8", errors="replace", start_new_session=True)
    except OSError as error:
        raise PerfError(f"{bench['name']}: cannot run {' '.join(command)}: {error}") from error
    try:
        stdout, stderr = process.communicate(timeout=timeout)
    except subprocess.TimeoutExpired:
        kill_group(process)
        try:
            stdout, stderr = process.communicate(timeout=KILL_WAIT_SECONDS)
            ended = f"killed the process group of pid {process.pid}"
        except subprocess.TimeoutExpired:
            stdout, stderr = "", ""
            for pipe in (process.stdout, process.stderr):
                pipe.close()
            if process.poll() is None:
                ended = f"pid {process.pid} is stuck: it ignores SIGKILL and is left behind (in the kernel? `ps -o pid,stat -p {process.pid}`)"
            else:  # the direct child is gone: a process of its group holds the pipes
                ended = f"a process of the group {process.pid} ignores SIGKILL and is left behind (`ps -o pid,stat -g {process.pid}`)"
        except BaseException:
            kill_group(process)
            raise
        done = subprocess.CompletedProcess(command, process.returncode, stdout, stderr)
        raise failed_run(bench, root, f"{what} timed out after {timeout} s, {ended}", command, done) from None
    except BaseException:  # Ctrl+C: the group must not outlive the runner
        kill_group(process)
        raise
    return subprocess.CompletedProcess(command, process.returncode, stdout, stderr)


def failed_run(bench: dict, root: Path, what: str, command: list[str], done: subprocess.CompletedProcess) -> PerfError:
    """The error of a run that failed. The whole output goes to `build/perf/<name>-failed.log`: the message keeps a tail of stdout and of stderr apart,
    because a program that logs to stderr (the engine) would push the end of its stdout (gtest's `[  FAILED  ]` list) out of one shared tail."""
    log = root / "build" / "perf" / f"{bench['name']}-failed.log"
    log.parent.mkdir(parents=True, exist_ok=True)
    log.write_text(f"$ {' '.join(command)}\nexit code {done.returncode}\n--- stdout\n{done.stdout}\n--- stderr\n{done.stderr}", encoding="utf-8")
    return PerfError(f"{bench['name']}: {what}: {' '.join(command)}\nthe whole output: {log}\n--- stdout (tail)\n{done.stdout[-1500:]}\n--- stderr (tail)\n{done.stderr[-500:]}")


def run_once(bench: dict, root: Path, preset: str) -> dict[str, float]:
    command = expand(bench["command"], root, preset)
    started = time.perf_counter()
    done = run_command(bench, root, command, "the run", working_folder(bench, root, preset))
    wall = time.perf_counter() - started
    if done.returncode == EXIT_SKIPPED:
        reasons = [line[len(SKIP_PREFIX):].strip() for line in done.stdout.splitlines() if line.startswith(SKIP_PREFIX)]
        if reasons:  # without the line an exit code 77 is a failure like any other
            raise Skipped(reasons[-1])
    if done.returncode != 0:
        raise failed_run(bench, root, f"exit code {done.returncode}", command, done)
    return read_metrics(bench, done.stdout, wall)


def record_trace(bench: dict, root: Path, preset: str, trace: Path) -> list[str]:
    """Runs the benchmark's `traceCommand` once in the profile build; the trace lands in `trace`. Returns the command."""
    if not bench.get("traceCommand"):
        raise PerfError(f"{bench['name']}: no 'traceCommand' (the program cannot write a trace): use a sampling profiler (perf-investigate)")
    command = expand(bench["traceCommand"], root, preset, str(trace.resolve()))
    done = run_command(bench, root, command, "the trace run", working_folder(bench, root, preset))
    if done.returncode != 0 or not trace.is_file():
        raise failed_run(bench, root, f"the trace run failed (exit {done.returncode})", command, done)
    return command


def measure(bench: dict, root: Path, preset: str, repetitions: int, progress) -> dict[str, list[float]]:
    for _ in range(bench.get("warmup", DEFAULT_WARMUP)):
        run_once(bench, root, preset)
    samples: dict[str, list[float]] = {name: [] for name in bench["metrics"]}
    for index in range(repetitions):
        progress(f"{bench['name']} {index + 1}/{repetitions}")
        for name, value in run_once(bench, root, preset).items():
            samples[name].append(value)
    return samples


def compare_with(results: dict, baseline: dict | None, bench_set: dict, threshold: float) -> dict:
    """Per benchmark: per metric the summary, the baseline's and the comparison; and the benchmark's verdict."""
    specs = {bench["name"]: bench for bench in bench_set["benchmarks"]}
    report = {}
    for name, result in results.items():
        old_bench = (baseline or {}).get("benchmarks", {}).get(name)
        metrics, verdicts = {}, []
        for metric, data in result["metrics"].items():
            spec = specs[name]["metrics"][metric]
            new = perf_stats.Summary.from_json(data)
            row = {"new": data, "unit": spec.get("unit", ""), "better": spec.get("better", "lower"), "gate": spec.get("gate", True)}
            old_data = (old_bench or {}).get("metrics", {}).get(metric)
            if old_data:
                old = perf_stats.Summary.from_json(old_data)
                comparison = perf_stats.compare(new, old, row["better"], spec.get("thresholdPercent", threshold))
                row.update(old=old_data, deltaPercent=comparison.percent, half=comparison.half, verdict=comparison.verdict)
            else:
                row["verdict"] = perf_stats.NEW
            if row["gate"]:
                verdicts.append(row["verdict"])
            metrics[metric] = row
        report[name] = {"verdict": perf_stats.benchmark_verdict(verdicts), "baselineCommit": (old_bench or {}).get("commit"), "metrics": metrics}
    return report


def results_of_report(path: Path, bench_set: dict, fingerprint: dict, allow_dirty: bool) -> tuple[dict, str]:
    """The results and the preset of a `--json` report, checked against this machine and the set: only a report the runner wrote here, of the
    set as it is now, becomes a baseline. Every benchmark keeps the commit it was measured on."""
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as error:
        raise PerfError(f"{path}: not a report of perf.py: {error}") from error
    if "results" not in data or "area" not in data:
        raise PerfError(f"{path}: a report without its samples (written before --from-report existed): measure again with --update-baseline")
    if data["area"] != bench_set["area"] or data.get("preset") != bench_set["preset"]:
        raise PerfError(f"{path}: measured for area {data['area']} in {data.get('preset')}, the set is area {bench_set['area']} in {bench_set['preset']}")
    if data.get("machine") != fingerprint:
        raise PerfError(f"{path}: measured on another machine ({perf_baseline.machine_slug(data['machine'])}): one machine, one baseline")
    specs = {bench["name"]: bench for bench in bench_set["benchmarks"]}
    for name, result in data["results"].items():
        if name not in specs or set(result["metrics"]) != set(specs[name]["metrics"]):
            raise PerfError(f"{path}: benchmark '{name}' is not in the set as it is now (its metrics changed or it was removed): measure again")
        if "dirty" in result["commit"] and not allow_dirty:
            raise PerfError(f"{path}: '{name}' was measured with uncommitted changes ({result['commit']}): a baseline names a commit (--allow-dirty to record it anyway)")
    return data["results"], data["preset"]


def plan_name(bench_set: dict, fingerprint: dict) -> str:
    return perf_baseline.baseline_name(bench_set["area"], perf_baseline.machine_slug(fingerprint))


def read_baseline(bench_set: dict, fingerprint: dict, args) -> tuple[str, str | None, dict | None]:
    """The plan name, its text (None when there is none yet) and its newest record. Raises StoreError when the store cannot be read: an
    update must never take that for a plan that does not exist and write over its history."""
    name = plan_name(bench_set, fingerprint)
    if args.baseline_file:
        path = Path(args.baseline_file)
        content = path.read_text(encoding="utf-8") if path.is_file() else None
    else:
        content = perf_baseline.read_store(name, args.env_file)
    return name, content, perf_baseline.latest_record(content) if content else None


def write_baseline(content: str | None, baseline: dict | None, results: dict, preset: str, fingerprint: dict, bench_set: dict, name: str, args) -> None:
    record = perf_baseline.merge_record(baseline, results, datetime.date.today().isoformat(), preset, fingerprint)
    updated = perf_baseline.append_record(content, bench_set["area"], fingerprint, record)
    if args.baseline_file:
        Path(args.baseline_file).write_text(updated, encoding="utf-8")
        print(f"baseline written to {args.baseline_file}")
    else:
        print(f"baseline: {perf_baseline.write_store(name, updated, args.env_file)}")


def format_report(report: dict) -> str:
    lines = [f"{'benchmark / metric':<44} {'mean':>12} {'± 95%':>10} {'baseline':>12} {'change':>9}  verdict"]
    for name, bench in report.items():
        base = f" (baseline {bench['baselineCommit']})" if bench["baselineCommit"] else " (no baseline)"
        lines.append(f"{name}{base}: {bench['verdict'].upper()}")
        for metric, row in bench["metrics"].items():
            label = f"  {metric} [{row['unit']}, {row['better']}{'' if row['gate'] else ', info'}]"
            old = f"{row['old']['mean']:>12.4g}" if "old" in row else f"{'-':>12}"
            change = f"{row['deltaPercent']:>+8.1f}%" if "old" in row else f"{'':>9}"
            lines.append(f"{label[:44]:<44} {row['new']['mean']:>12.4g} {row['new']['half']:>10.3g} {old} {change}  {row['verdict']}")
    return "\n".join(lines)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--rules", default=str(RULES_FILE), help="the rules file with the benchmark set (default .claude/rules/perf-project.md)")
    parser.add_argument("--group", default=DEFAULT_GROUP,
                        help=f"the benchmarks of this group (a benchmark's 'group', default {DEFAULT_GROUP}; {ALL_GROUPS}: every group); --only picks by name across groups")
    parser.add_argument("--fast", action="store_true", help="only the benchmarks marked fast (the merge sentinel)")
    parser.add_argument("--only", help="comma-separated benchmark names")
    parser.add_argument("--repetitions", type=int, help="runs per benchmark (default: the benchmark's, else the set's, else 5)")
    parser.add_argument("--no-build", action="store_true", help="use the executables as they are")
    parser.add_argument("--baseline-file", help="compare with this local baseline plan instead of the store's (offline, tests)")
    parser.add_argument("--update-baseline", action="store_true", help="append the results to the baseline in the store (the owner's word only)")
    parser.add_argument("--env-file", help="the .env whose token reads and writes the baseline in the store (default: the checkout's)")
    parser.add_argument("--allow-dirty", action="store_true", help="let --update-baseline record a commit with uncommitted changes")
    parser.add_argument("--from-report", metavar="FILE", help="with --update-baseline: record the run of this --json report instead of measuring")
    parser.add_argument("--json", help="write the full report to this file (with the samples: --from-report records it later)")
    parser.add_argument("--list", action="store_true", help="print the benchmarks of the set and stop")
    parser.add_argument("--trace", metavar="NAME", help="record a Chrome trace of one benchmark in the set's profile preset and summarize it (perf-investigate)")
    parser.add_argument("--trace-file", help="where --trace writes the trace (default build/perf/<name>-trace.json, git-ignored)")
    args = parser.parse_args()

    root = Path.cwd()
    try:
        bench_set = load_set(root / args.rules)
        benches = bench_set["benchmarks"]
        if args.list:
            for bench in benches:
                own_preset = f"[{bench['preset']}] " if "preset" in bench else ""
                group = bench.get("group", DEFAULT_GROUP)
                print(f"{bench['name']:<28} {group:<6} {'fast' if bench.get('fast') else '    '}  {', '.join(bench['metrics'])}  {own_preset}{bench.get('about', '')}")
            return 0
        if args.trace:
            matches = [bench for bench in benches if bench["name"] == args.trace]
            if not matches:
                raise PerfError(f"unknown benchmark: {args.trace}")
            profile = trace_preset_of(matches[0], bench_set)
            if not args.no_build:
                print(f"build {profile}", file=sys.stderr)
                build(root, profile, matches[0].get("targets", bench_set.get("targets", [])))
            trace = Path(args.trace_file) if args.trace_file else root / "build" / "perf" / f"{args.trace}-trace.json"
            trace.parent.mkdir(parents=True, exist_ok=True)
            command = record_trace(matches[0], root, profile, trace)
            print(f"trace of {args.trace} ({profile}, commit {commit_of(root)}): {trace.resolve()}\ncommand: {' '.join(command)}\n")
            import trace_summary  # noqa: PLC0415 - only this mode needs it

            print(trace_summary.format_text(trace_summary.summarize(*trace_summary.load_trace(str(trace))), 25))
            return 0
        if args.from_report:
            if not args.update_baseline or args.only or args.fast or args.repetitions or args.json:
                raise PerfError("--from-report goes with --update-baseline alone: it records the whole report as it was measured")
            if not args.baseline_file:
                perf_baseline.require_area(bench_set["area"], args.env_file)
            fingerprint = perf_baseline.machine_fingerprint()
            results, preset = results_of_report(Path(args.from_report), bench_set, fingerprint, args.allow_dirty)
            name, content, baseline = read_baseline(bench_set, fingerprint, args)
            print(f"recording {', '.join(results)} of {args.from_report} ({', '.join(sorted({r['commit'] for r in results.values()}))})")
            write_baseline(content, baseline, results, preset, fingerprint, bench_set, name, args)
            return 0
        if args.only:
            wanted = set(args.only.split(","))
            unknown = wanted - {bench["name"] for bench in benches}
            if unknown:
                raise PerfError(f"unknown benchmarks: {', '.join(sorted(unknown))}")
            benches = [bench for bench in benches if bench["name"] in wanted]
        elif args.group != ALL_GROUPS:
            groups = {bench.get("group", DEFAULT_GROUP) for bench in benches}
            if args.group not in groups:
                raise PerfError(f"unknown group: {args.group} (the set has {', '.join(sorted(groups))}, or {ALL_GROUPS})")
            benches = [bench for bench in benches if bench.get("group", DEFAULT_GROUP) == args.group]
        if args.fast:
            benches = [bench for bench in benches if bench.get("fast")]
        if not benches:
            raise PerfError("no benchmark to run")
        preset = bench_set["preset"]
        repetitions = args.repetitions or bench_set.get("repetitions", DEFAULT_REPETITIONS)
        commit = commit_of(root)
        if args.update_baseline and "dirty" in commit and not args.allow_dirty:
            raise PerfError(f"the tree has uncommitted changes ({commit}): a baseline names a commit (--allow-dirty to record it anyway)")
        if args.update_baseline and not args.baseline_file:
            perf_baseline.require_area(bench_set["area"], args.env_file)
        fingerprint = perf_baseline.machine_fingerprint()
        unavailable = ""
        try:
            name, content, baseline = read_baseline(bench_set, fingerprint, args)
        except perf_baseline.StoreError as error:
            if args.update_baseline:
                raise
            name, content, baseline, unavailable = plan_name(bench_set, fingerprint), None, None, str(error)
            print(f"perf: baseline unavailable, nothing is compared: {unavailable}", file=sys.stderr)

        benches, skipped = check_requirements(benches, bench_set, root)
        for skipped_name, reason in skipped.items():
            print(f"skipped: {skipped_name}: {reason}", file=sys.stderr)
        if not args.no_build:
            for built, targets in build_plan(benches, bench_set).items():
                print(f"build {built}: {', '.join(targets) or 'all'}", file=sys.stderr)
                build(root, built, targets)
        results, failed = {}, {}
        for bench in benches:
            runs = args.repetitions or bench.get("repetitions", repetitions)
            try:
                samples = measure(bench, root, preset_of(bench, bench_set), runs, lambda text: print(text, file=sys.stderr))
            except Skipped as reason:
                skipped[bench["name"]] = str(reason)
                print(f"skipped: {bench['name']}: {reason}", file=sys.stderr)
                continue
            except PerfError as error:  # this benchmark's failure: the others keep their results
                failed[bench["name"]] = str(error)
                print(f"failed: {bench['name']}: {error}", file=sys.stderr)
                continue
            results[bench["name"]] = {
                "commit": commit,
                **({"preset": bench["preset"]} if "preset" in bench else {}),
                "repetitions": runs,
                "metrics": {metric: {**perf_stats.summarize(values).to_json(), "samples": values} for metric, values in samples.items()},
            }
        report = compare_with(results, baseline, bench_set, bench_set.get("thresholdPercent", DEFAULT_THRESHOLD_PERCENT))
        state = " (unavailable: nothing compared)" if unavailable else "" if baseline else " (none yet)"
        print(f"{bench_set['area']} on {perf_baseline.machine_slug(fingerprint)}, {preset}, commit {commit}, {repetitions} runs each, baseline {name}{state}")
        print(format_report(report))
        for skipped_name, reason in skipped.items():
            print(f"{skipped_name}: SKIPPED ({reason})")
        for failed_name, reason in failed.items():
            print(f"{failed_name}: FAILED ({reason.splitlines()[0]})")
        if args.json:
            data = {"area": bench_set["area"], "commit": commit, "preset": preset, "machine": fingerprint, "baseline": name, "report": report, "results": results, "skipped": skipped, "failed": failed}
            if unavailable:
                data["baselineError"] = unavailable
            Path(args.json).write_text(json.dumps(data, indent=2), encoding="utf-8")
        if args.update_baseline and failed:
            kept = f"the measured ones are in {args.json}" if args.json else "measure again with --json to keep the measured ones"
            print(f"perf: not written to the baseline: {', '.join(failed)} failed ({kept}: --update-baseline --from-report)", file=sys.stderr)
        elif args.update_baseline and results:
            write_baseline(content, baseline, results, preset, fingerprint, bench_set, name, args)
        regressed = [name for name, bench in report.items() if bench["verdict"] == perf_stats.REGRESSION]
        return 1 if failed else EXIT_REGRESSION if regressed else 0
    except (PerfError, perf_baseline.StoreError, subprocess.CalledProcessError) as error:
        print(f"perf: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
