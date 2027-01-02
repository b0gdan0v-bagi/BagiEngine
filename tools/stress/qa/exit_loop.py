#!/usr/bin/env python3
"""Starts and closes BagiStress many times on a GPU backend, under load, and tallies how each run ended.

    python tools/stress/qa/exit_loop.py --exe build/windows-clang-release/bin/BagiStress.exe --backend vulkan --runs 1000 \\
        --parallel 6 --burn 12 --gpu-load 1 --out <dir outside the repository> [-- <arguments of the app>]

For a crash that shows only at exit, on a thread of the graphics driver, once in very many runs. A run draws a few frames in a hidden window and quits by itself, so its
exit code is the app's own. It is `ok` only with exit code 0, the backend's start line and the app's result line: exit 0 without both is `not proven`, since a run that
never loaded a driver says nothing. An app in the editor (`-- --editor`) plays its scene only with `--record=<file>` beside it.

`--burn` adds busy Python processes, `--gpu-load` adds instances of the same executable that draw a large scene for as long as the series runs; `--env` changes the
environment of the measured runs only. The output of the first run and of every run that is not `ok` is kept in `--out` (a new temporary folder without it).

Exit codes: 0 every run is `ok`, 1 otherwise, 77 the executable or the backend is missing. Standard library only (and tools/control).
"""

import argparse
import json
import os
import subprocess
import sys
import tempfile
import threading
from collections import Counter
from pathlib import Path
from typing import Mapping, Sequence

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "control"))

from app_process import BACKEND_UNAVAILABLE_MARKER, build_app_command, process_stacks  # noqa: E402

EXIT_ALL_OK = 0
EXIT_NOT_ALL_OK = 1
EXIT_SKIPPED = 77

OK = "ok"
CRASH = "crash"
HANG = "hang"
FAILED = "failed"
NOT_PROVEN = "not proven"
VERDICTS = (OK, CRASH, HANG, FAILED, NOT_PROVEN)

# What the backend logs once its device exists
START_LINES = {"vulkan": "VulkanRendererBackend: Initialized successfully", "sdl-gpu-api": "SdlGpuRendererBackend: Initialized on"}
SCENE_ARGUMENTS = ("--stress-scene=cubes",)
RUN_ARGUMENTS = (*SCENE_ARGUMENTS, "--stress-count=50", "--stress-warmup=5", "--stress-frames=20")
LOAD_ARGUMENTS = (*SCENE_ARGUMENTS, "--stress-count=200000")  # no frame count: the runs do not end it
FIRST_NTSTATUS_ERROR = 0xC0000000  # a Windows process that died of an exception exits with its status code
FIRST_NEGATIVE_RETURN = 0xFFFF0000  # above it no status code: a small negative return of main, which Windows reports unsigned
DEFAULT_TIMEOUT = 180.0  # only ends a hung run
LOAD_POLL_SECONDS = 1.0
PROGRESS_EVERY = 100
# The input pipe closes when this script dies, so a killed series leaves no busy process behind
BURN_CODE = "import os, sys, threading\nthreading.Thread(target=lambda: (sys.stdin.buffer.read(), os._exit(0)), daemon=True).start()\nwhile True:\n    pass\n"
SEM_FAILCRITICALERRORS = 0x0001
SEM_NOOPENFILEERRORBOX = 0x8000


def run_command(exe: Path, backend: str, extra: Sequence[str] = (), app: Sequence[str] = RUN_ARGUMENTS) -> list[str]:
    """A hidden window on the real clock: the app ends by itself, so no client is needed and port 0 is never asked for."""
    return build_app_command(exe, 0, headless=False, manual_clock=False, extra=["--hidden-window", f"--backend={backend}", *app, *extra])


def has_result_line(output: str) -> bool:
    for line in output.splitlines():
        if line.startswith("{"):
            try:
                if "workMs" in json.loads(line):
                    return True
            except ValueError:
                pass
    return False


def verdict(exit_code: int | None, output: str, backend: str) -> str:
    """How a run ended; `exit_code` is None for a run the time limit ended. A negative code is a POSIX signal."""
    if exit_code is None:
        return HANG
    if exit_code < 0 or FIRST_NTSTATUS_ERROR <= exit_code < FIRST_NEGATIVE_RETURN:
        return CRASH
    if exit_code != 0:
        return FAILED
    return OK if START_LINES[backend] in output and has_result_line(output) else NOT_PROVEN


def code_text(exit_code: int | None) -> str:
    if exit_code is None:
        return "none (killed at the time limit)"
    return f"0x{exit_code:08X}" if exit_code >= FIRST_NTSTATUS_ERROR else str(exit_code)


def inside_git_work_tree(path: Path) -> bool:
    return any((folder / ".git").exists() for folder in (path, *path.parents))


def let_crashes_be_logged() -> None:
    """No dialog of the loader or of a missing file holds a child, which inherits this. SEM_NOGPFAULTERRORBOX is cleared even when a shell
    handed it down: with it Windows writes no "Application Error" event, which is where the faulting module of a crash is read."""
    if sys.platform == "win32":
        import ctypes

        ctypes.windll.kernel32.SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX)


class Processes:
    """Every process the script started and has not waited for; stop() kills them and refuses new ones."""

    def __init__(self) -> None:
        self._lock = threading.Lock()
        self._running: set[subprocess.Popen] = set()
        self.stopping = threading.Event()

    def start(self, command: Sequence[str], **options: object) -> subprocess.Popen | None:
        with self._lock:
            if self.stopping.is_set():
                return None
            process = subprocess.Popen(command, **options)
            self._running.add(process)
            return process

    def forget(self, process: subprocess.Popen) -> None:
        with self._lock:
            self._running.discard(process)

    def stop(self) -> None:
        with self._lock:
            self.stopping.set()
            running = list(self._running)
        for process in running:
            process.kill()
        for process in running:
            process.wait()


def start_app(processes: Processes, command: Sequence[str], folder: Path, env: Mapping[str, str] | None) -> subprocess.Popen | None:
    """The app with its output in `<folder>/output.log`."""
    folder.mkdir(parents=True, exist_ok=True)
    with open(folder / "output.log", "wb") as log:
        return processes.start(command, cwd=folder, env=env, stdout=log, stderr=subprocess.STDOUT)


def read_output(folder: Path) -> str:
    return (folder / "output.log").read_text(encoding="utf-8", errors="replace")


class Load:
    """The busy processes and the GPU load beside the series; a GPU load that ends is started again and counted."""

    def __init__(self, processes: Processes, exe: Path, backend: str, burn: int, gpu_load: int, out: Path) -> None:
        self._processes = processes
        self._command = run_command(exe, backend, app=LOAD_ARGUMENTS)
        self._burn = burn
        self._folders = [out / f"load{index}" for index in range(gpu_load)]
        self._out = out
        self._done = threading.Event()
        self._watcher = threading.Thread(target=self._watch, daemon=True)
        self._gpu: list[subprocess.Popen | None] = []
        self.ended: list[int] = []  # exit codes of the GPU load instances that ended by themselves

    def start(self) -> None:
        for _ in range(self._burn):
            self._processes.start([sys.executable, "-I", "-c", BURN_CODE], stdin=subprocess.PIPE, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        self._gpu = [start_app(self._processes, self._command, folder, None) for folder in self._folders]
        self._watcher.start()

    def finish(self) -> None:
        self._done.set()
        if self._watcher.is_alive():
            self._watcher.join()

    def _watch(self) -> None:
        while not self._done.wait(LOAD_POLL_SECONDS):
            for index, process in enumerate(self._gpu):
                if process is None or process.poll() is None or self._processes.stopping.is_set():
                    continue
                self._processes.forget(process)
                self.ended.append(process.returncode)
                (self._out / f"load-ended{len(self.ended)}.log").write_text(read_output(self._folders[index]), encoding="utf-8")
                self._gpu[index] = start_app(self._processes, self._command, self._folders[index], None)


class Series:
    def __init__(self, processes: Processes, command: Sequence[str], backend: str, runs: int, env: Mapping[str, str] | None, timeout: float, out: Path) -> None:
        self._processes = processes
        self._command = command
        self._backend = backend
        self._runs = runs
        self._env = env
        self._timeout = timeout
        self._out = out
        self._lock = threading.Lock()
        self._next = 1
        self.tally: Counter[str] = Counter()
        self.codes: Counter[int] = Counter()
        self.error: BaseException | None = None

    def take(self) -> int | None:
        with self._lock:
            if self._next > self._runs or self._processes.stopping.is_set():
                return None
            self._next += 1
            return self._next - 1

    def run(self, index: int, slot: int) -> tuple[str, str] | None:
        """One run in the folder of its slot: (verdict, output), or None when the series is being stopped."""
        folder = self._out / f"slot{slot}"
        process = start_app(self._processes, self._command, folder, self._env)
        if process is None:
            return None
        stacks = ""
        try:
            code = process.wait(timeout=self._timeout)
        except subprocess.TimeoutExpired:
            stacks = process_stacks(process.pid)
            code = None
            process.kill()
            process.wait()
        finally:
            if process.returncode is not None:
                self._processes.forget(process)
        if self._processes.stopping.is_set():  # a Ctrl+C reaches the children too: their codes say nothing
            return None
        output = read_output(folder)
        result = verdict(code, output, self._backend)
        with self._lock:
            self.tally[result] += 1
            if code not in (0, None):
                self.codes[code] += 1
            done = sum(self.tally.values())
        if result != OK or index == 1:
            header = f"run {index}, {result}, exit code {code_text(code)}, pid {process.pid}\n{' '.join(self._command)}\n\n"
            threads = f"\n--- threads at the kill ---\n{stacks}\n" if stacks else ""
            path = self._out / f"run{index:05d}-{result.replace(' ', '-')}.log"
            path.write_text(header + output + threads, encoding="utf-8")
            if result != OK:
                print(f"run {index}: {result}, exit code {code_text(code)}, pid {process.pid}, {path}", flush=True)
        if done % PROGRESS_EVERY == 0:
            print(f"{done} of {self._runs}: {describe(self.tally)}", flush=True)
        return result, output

    def work(self, slot: int) -> None:
        try:
            while (index := self.take()) is not None:
                self.run(index, slot)
        except BaseException as error:  # a worker that dies must not leave a shorter series that reads as a pass
            self.error = error
            self._processes.stopping.set()


def describe(tally: Mapping[str, int]) -> str:
    return ", ".join(f"{name} {tally.get(name, 0)}" for name in VERDICTS)


def parse_variable(text: str) -> tuple[str, str]:
    name, separator, value = text.partition("=")
    if not name or not separator:
        raise argparse.ArgumentTypeError(f"{text!r} is not NAME=VALUE")
    return name, value


def parse_arguments(argv: Sequence[str]) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--exe", type=Path, required=True, help="the BagiStress executable")
    parser.add_argument("--backend", choices=sorted(START_LINES), required=True)
    parser.add_argument("--runs", type=int, required=True, help="how many times the app is started and closed")
    parser.add_argument("--parallel", type=int, default=1, help="runs at once (default 1)")
    parser.add_argument("--burn", type=int, default=0, help="busy Python processes beside the runs")
    parser.add_argument("--gpu-load", type=int, default=0, help="instances of the executable drawing a large scene beside the runs")
    parser.add_argument("--env", type=parse_variable, action="append", default=[], help="NAME=VALUE for the measured runs, repeatable")
    parser.add_argument("--out", type=Path, help="where the outputs go (outside every git work tree; default a new temporary folder)")
    parser.add_argument("--timeout", type=float, default=DEFAULT_TIMEOUT, help=f"seconds before a run is a hang (default {DEFAULT_TIMEOUT:g})")
    own = list(argv)
    extra: list[str] = []
    if "--" in own:
        extra = own[own.index("--") + 1 :]
        own = own[: own.index("--")]
    args = parser.parse_args(own)
    args.extra = extra
    if args.runs < 1 or args.parallel < 1 or args.burn < 0 or args.gpu_load < 0 or args.timeout <= 0:
        parser.error("--runs and --parallel are 1 or more, --burn and --gpu-load 0 or more, --timeout above 0")
    if args.out is not None and inside_git_work_tree(args.out.expanduser().resolve()):
        parser.error(f"--out {args.out} is inside a git work tree")
    return args


def main(argv: Sequence[str] | None = None) -> int:
    args = parse_arguments(sys.argv[1:] if argv is None else argv)
    exe = args.exe.resolve()
    if not exe.is_file():
        print(f"SKIPPED: {exe} does not exist")
        return EXIT_SKIPPED
    out = args.out.expanduser().resolve() if args.out else Path(tempfile.mkdtemp(prefix="bagi-exit-loop-"))
    out.mkdir(parents=True, exist_ok=True)
    env = {**os.environ, **dict(args.env)} if args.env else None
    let_crashes_be_logged()

    processes = Processes()
    series = Series(processes, run_command(exe, args.backend, args.extra), args.backend, args.runs, env, args.timeout, out)
    load = Load(processes, exe, args.backend, args.burn, args.gpu_load, out)
    setup = " ".join([f"backend {args.backend}", f"{args.runs} runs", f"parallel {args.parallel}", f"burn {args.burn}", f"gpu-load {args.gpu_load}", *(f"{n}={v}" for n, v in args.env)])
    print(f"{exe}\n{setup}{' -- ' + ' '.join(args.extra) if args.extra else ''}\noutputs in {out}", flush=True)
    try:
        load.start()
        # The first run alone says whether this machine has the backend at all
        first = series.run(series.take(), 0)
        if first is not None and first[0] == FAILED and BACKEND_UNAVAILABLE_MARKER in first[1]:
            line = next(line for line in first[1].splitlines() if BACKEND_UNAVAILABLE_MARKER in line)
            print(f"SKIPPED: {line}")
            return EXIT_SKIPPED
        workers = [threading.Thread(target=series.work, args=(slot,), daemon=True) for slot in range(args.parallel)]
        for worker in workers:
            worker.start()
        for worker in workers:
            while worker.is_alive():  # a join without a limit holds a Ctrl+C back on Windows
                worker.join(LOAD_POLL_SECONDS)
    finally:
        load.finish()
        processes.stop()
    if series.error is not None:
        raise series.error

    print(describe(series.tally))
    for code, count in sorted(series.codes.items()):
        print(f"exit code {code_text(code)}: {count}")
    if load.ended:
        print(f"GPU load instances that ended by themselves: {len(load.ended)}, exit codes {', '.join(code_text(code) for code in load.ended)}")
    return EXIT_ALL_OK if series.tally[OK] == args.runs else EXIT_NOT_ALL_OK


if __name__ == "__main__":
    sys.exit(main())
