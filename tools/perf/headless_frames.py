"""Frames of an app without a visible window: a benchmark command of the perf runner. Standard library only.

    python3 tools/perf/headless_frames.py --exe build/macos-release/bin/BagiStress --frames 600
    python3 tools/perf/headless_frames.py --exe ... --call perform_action '{"type": "set_count", "count": 1000}' --frames 600 --trace trace.json

`--backend sdl-gpu|sdl-gpu-api|vulkan` runs the app on that GPU backend in a hidden window instead of `--headless`, uncapped by the display. A machine
without it is not an error: the line `skip: <the app's own words>` and exit code 77, as in `stress_frames.py`.

Starts the app `--headless --manual-clock` on a free port, runs the `--call`s (method and JSON params, in order; a `step` follows each so
the scene reacts), steps `--warmup` frames, then `--frames` frames in steps of at most `--chunk`, and prints **one JSON line**: the wall
time of the measured steps (`framesPerSecond`, `wallMsPerFrame`) and the means of `frame_stats` over the measured frames (`cpuMs`, the
stage times, `workMs` (the CPU time without the present, which headless is the software renderer's copy and most of the frame, and without the wait for a GPU), draw calls, primitives, triangles, texture switches, batch breaks by reason (`batchBreak<Reason>`), upload bytes, allocations; the allocations are 0 without `ENGINE_PROFILER_ALLOC`; `gpuMs` over the frames that have a value, 0 when none, so 0 on the headless software renderer). The frames
have `dt` 1/60 of game time, so animations run as in a real app; the wall time is the CPU of the frames, nothing waits for a display.
`--trace FILE` passes `--trace=FILE` to the app (a profile build), recorded over the whole run; `MarkTraceStart` is not reachable from
here, so the warm-up is in the trace too.
"""

import argparse
import json
import sys
import time
from pathlib import Path
from typing import Sequence

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "control"))

from app_process import AppLaunchError, AppProcess, build_app_command, free_port  # noqa: E402
from stress_frames import BACKENDS, DEFAULT_BACKEND, EXIT_SKIPPED, BackendUnavailable, unavailable_reason  # noqa: E402

FRAME_STATS_MAX = 240  # ProfilerControl: frame_stats keeps at most this many frames
STEP_DT = 1.0 / 60.0
MS_PER_SECOND = 1000.0


def mean(values: list[float]) -> float:
    return sum(values) / len(values) if values else 0.0


def percentile(values: list[float], fraction: float) -> float:
    if not values:
        return 0.0
    ordered = sorted(values)
    return ordered[min(len(ordered) - 1, int(fraction * len(ordered)))]


def summarize_frames(frames: list[dict]) -> dict:
    """The means of the `frame_stats` frames (and the 95th percentile of the CPU time)."""
    cpu = [frame["cpuMs"] for frame in frames]
    result = {
        "statFrames": len(frames),
        "cpuMs": mean(cpu),
        "cpuMsP95": percentile(cpu, 0.95),
        "drawCalls": mean([frame["drawCalls"] for frame in frames]),
        "primitives": mean([frame["primitives"] for frame in frames]),
        "triangles": mean([frame["triangles"] for frame in frames]),
        "textureSwitches": mean([frame["textureSwitches"] for frame in frames]),
        "allocsPerFrame": mean([frame["allocCount"] for frame in frames]),
        "allocBytesPerFrame": mean([frame["allocBytes"] for frame in frames]),
        # None is a renderer that cannot time the GPU, 0 a frame it has no value for yet
        "gpuMs": mean([frame["gpuMs"] for frame in frames if frame["gpuMs"]]),
    }
    for key in ("geometryUploadBytes", "textureUploadBytes"):
        result[key] = mean([frame[key] for frame in frames])
    for reason in frames[0]["batchBreaks"] if frames else {}:
        result[f"batchBreak{reason}"] = mean([frame["batchBreaks"][reason] for frame in frames])
    for stage in frames[0]["stagesMs"] if frames else {}:
        result[f"{stage}Ms"] = mean([frame["stagesMs"][stage] for frame in frames])
    # Neither follows the scene: the present (headless the software renderer's copy, most of a frame) and the wait for a GPU
    result["workMs"] = result["cpuMs"] - result.get("PresentMs", 0.0) - result.get("WaitMs", 0.0)
    return result


def app_command(exe: Path, port: int, backend: str, extra: Sequence[str]) -> list[str]:
    """The software renderer is the headless run; a GPU backend needs a window, hidden so that nothing shows on the screen."""
    if backend == DEFAULT_BACKEND:
        return build_app_command(exe, port, extra=["--draw-steps", *extra])
    return build_app_command(exe, port, headless=False, extra=["--hidden-window", f"--backend={backend}", *extra])


def run(args: argparse.Namespace) -> dict:
    exe = Path(args.exe).resolve()
    port = free_port()
    extra = (f"--trace={Path(args.trace).resolve()}",) if args.trace else ()
    with AppProcess(app_command(exe, port, args.backend, extra), cwd=exe.parent) as app:
        try:
            client = app.connect(port)
        except AppLaunchError:
            reason = unavailable_reason(app.log_path)
            if reason is None:
                raise
            raise BackendUnavailable(reason) from None
        try:
            for method, params in args.call:
                client.call(method, json.loads(params) if params else None)
                client.call("step", {"frames": 1, "dt": STEP_DT})
            if args.warmup:
                client.call("step", {"frames": args.warmup, "dt": STEP_DT})
            frames: list[dict] = []
            left = args.frames
            wall = 0.0
            while left > 0:
                count = min(left, args.chunk)
                started = time.perf_counter()
                client.call("step", {"frames": count, "dt": STEP_DT})
                wall += time.perf_counter() - started
                stats = client.call("frame_stats", {"frames": min(count, FRAME_STATS_MAX)})
                frames.extend(stats["frames"])
                left -= count
            allocs = client.call("frame_stats", {"frames": 1}).get("allocTracking", False)
        finally:
            try:
                client.call("quit")
            except Exception:  # noqa: BLE001 - the game may close the connection as it quits
                pass
    result = {
        "frames": args.frames,
        "wallMs": wall * MS_PER_SECOND,
        "wallMsPerFrame": wall * MS_PER_SECOND / args.frames,
        "framesPerSecond": args.frames / wall if wall else 0.0,
        "allocTracking": allocs,
    }
    result.update(summarize_frames(frames))
    return result


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--exe", required=True, help="the app executable")
    parser.add_argument("--frames", type=int, default=600, help="measured frames (default 600)")
    parser.add_argument("--warmup", type=int, default=120, help="frames stepped before measuring (default 120)")
    parser.add_argument("--chunk", type=int, default=FRAME_STATS_MAX, help=f"frames per step, at most {FRAME_STATS_MAX} (frame_stats keeps that many)")
    parser.add_argument("--call", nargs=2, action="append", default=[], metavar=("METHOD", "PARAMS"), help="a control call before the warm-up; PARAMS is JSON or ''")
    parser.add_argument("--backend", choices=BACKENDS, default=DEFAULT_BACKEND, help="the renderer: software (headless, default) or a GPU backend in a hidden window; a machine without it skips")
    parser.add_argument("--trace", help="record a Chrome trace into this file (a profile build)")
    args = parser.parse_args()
    if args.frames < 1 or not 1 <= args.chunk <= FRAME_STATS_MAX:
        parser.error(f"--frames must be at least 1 and --chunk 1..{FRAME_STATS_MAX}")
    try:
        print(json.dumps(run(args), sort_keys=True))
    except BackendUnavailable as skipped:
        print(f"skip: {skipped}")
        return EXIT_SKIPPED
    return 0


if __name__ == "__main__":
    sys.exit(main())
