"""The ramps of the scenes of BagiStress that draw, on every backend, as one markdown table of `objectsAt60fps`. Standard library only.

    python3 tools/perf/stress_matrix.py --exe build/macos-release/bin/BagiStress [--scenes sprites,ui,cubes,crowd,vegetation]
        [--backends software,sdl-gpu,vulkan,sdl-gpu-api] [--repetitions N] [--budget-ms MS] [--out table.md]

Every cell is the median of `--repetitions` ramps of `stress_frames.py` with `--measure cpu`, which holds the backend's wait for the GPU, so a
backend whose GPU is behind shows it. A backend this machine lacks is `not available`, a 3D scene on a backend without 3D is `no 3D`
(neither is a failure); a count that any of its runs gave as `capped`, `aborted` or `unverified` says so. A run that fails makes the cell
`failed`, with its error on stderr, and the exit code 1. The table goes to stdout (and `--out`), the progress to stderr. The numbers are
of this machine under its present load, and the scenes do not compare with one another (`tools/stress/CLAUDE.md`, "Ramp mode").
"""

import argparse
import json
import statistics
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import perf_baseline  # noqa: E402
import stress_frames  # noqa: E402

SCENES = ("sprites", "ui", "cubes", "crowd", "vegetation")
BACKENDS = ("software", "sdl-gpu", "vulkan", "sdl-gpu-api")
MEASURE = "cpu"
NOT_AVAILABLE = "not available"
NO_3D = "no 3D"
FAILED = "failed"


def cell_of(lines: list[dict]) -> str:
    """The cell of the ramp lines of one scene on one backend: the median count and every doubt any of the runs had about its own."""
    count = round(statistics.median(line["objectsAt60fps"] for line in lines))
    marks = []
    if any(line["capped"] for line in lines):
        marks.append("capped")
    if any(line["aborted"] for line in lines):
        marks.append("aborted")
    if any(not line["verified"] and not line["aborted"] for line in lines):
        marks.append("unverified")
    return f"{count} ({', '.join(marks)})" if marks else str(count)


def measure(exe: Path, scene: str, backend: str, repetitions: int, budget_ms: str | None) -> tuple[str, str | None]:
    """The cell of `scene` on `backend` and, when the runs say why it has no number, that reason."""
    if scene in stress_frames.SCENES_3D and backend not in stress_frames.BACKENDS_3D:
        return NO_3D, None
    argv = ["--exe", str(exe), "--scene", scene, "--backend", backend, "--ramp", "--measure", MEASURE]
    if budget_ms is not None:
        argv += ["--budget-ms", budget_ms]
    args = stress_frames.parse_args(argv)
    lines = []
    try:
        for repetition in range(repetitions):
            print(f"stress_matrix: {scene} on {backend} ({repetition + 1}/{repetitions})", file=sys.stderr, flush=True)
            lines.append(json.loads(stress_frames.run(args)))
    except stress_frames.BackendUnavailable as unavailable:
        return NOT_AVAILABLE, str(unavailable)
    except stress_frames.NoThreeD as refusal:
        return NO_3D, str(refusal)
    except (stress_frames.StressRunError, stress_frames.AppLaunchError) as error:
        print(f"stress_matrix: {scene} on {backend}: {error}", file=sys.stderr)
        return FAILED, str(error).splitlines()[0]
    return cell_of(lines), None


def format_report(fingerprint: dict, backends: list[str], rows: dict[str, list[str]], notes: list[str], repetitions: int, budget_ms: str | None) -> str:
    budget = f"{budget_ms} ms" if budget_ms is not None else "the app's default (a frame of 60 fps)"
    text = [
        "## BagiStress ramp: objectsAt60fps per scene and backend",
        "",
        f"Machine: `{perf_baseline.machine_slug(fingerprint)}` `{json.dumps(fingerprint, sort_keys=True)}`.",
        f"Measure `{MEASURE}`, budget {budget}, median of {repetitions} run(s). Compare a row's backends, not the scenes.",
        "",
        f"| scene | {' | '.join(backends)} |",
        f"|---|{'---|' * len(backends)}",
    ]
    text += [f"| {scene} | {' | '.join(cells)} |" for scene, cells in rows.items()]
    if notes:
        text += [""] + [f"- {note}" for note in notes]
    return "\n".join(text) + "\n"


def name_list(allowed: tuple[str, ...]):
    """An argparse type: a comma-separated list of names out of `allowed`."""

    def parse(text: str) -> list[str]:
        names = [name.strip() for name in text.split(",") if name.strip()]
        unknown = [name for name in names if name not in allowed]
        if unknown or not names:
            raise argparse.ArgumentTypeError(f"takes {', '.join(allowed)}, not {text!r}")
        return names

    return parse


def publish(report: str, out: str | None) -> None:
    """Writes `out` and prints the report; neither a stdout that lacks a character of it nor an `out` that cannot be written loses the measured rounds."""
    sys.stdout.reconfigure(errors="backslashreplace")
    try:
        if out:
            Path(out).write_text(report, encoding="utf-8")
    finally:
        print(report, end="")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--exe", required=True, help="the BagiStress executable (a Release build)")
    parser.add_argument("--scenes", type=name_list(stress_frames.STEPPED_SCENES), default=list(SCENES), help=f"comma-separated (default {','.join(SCENES)})")
    parser.add_argument("--backends", type=name_list(stress_frames.BACKENDS), default=list(BACKENDS), help=f"comma-separated (default {','.join(BACKENDS)})")
    parser.add_argument("--repetitions", type=int, default=1, help="ramps per cell, of which the median is taken (default 1)")
    parser.add_argument("--budget-ms", help="the frame time in ms the ramp holds (the app's default: 16.6)")
    parser.add_argument("--out", help="also write the table into this file")
    args = parser.parse_args()
    exe = Path(args.exe).resolve()
    if args.repetitions < 1:
        parser.error("--repetitions must be at least 1")
    if not exe.is_file():
        parser.error(f"no executable at {exe}")

    rows: dict[str, list[str]] = {}
    notes = []
    failed = False
    for scene in args.scenes:
        rows[scene] = []
        for backend in args.backends:
            cell, reason = measure(exe, scene, backend, args.repetitions, args.budget_ms)
            rows[scene].append(cell)
            failed = failed or cell == FAILED
            if reason is not None:
                notes.append(f"{scene} on {backend}: {reason}")
    report = format_report(perf_baseline.machine_fingerprint(), args.backends, rows, notes, args.repetitions, args.budget_ms)
    publish(report, args.out)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
