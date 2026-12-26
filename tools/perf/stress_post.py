"""The extra frame time of the post steps and the ambient occlusion on a 3D scene of BagiStress, a markdown table per backend. Standard library only.

    python3 tools/perf/stress_post.py --exe build/macos-release/bin/BagiStress [--scene cubes|crowd|vegetation|terrain] [--backends vulkan,sdl-gpu-api]
        [--count N] [--frames N] [--warmup N] [--repetitions N] [--out table.md]

Each row is a fixed run of `stress_frames.py` with `--post <steps>` and, on the `ao-` rows, `--ao <quality>` (the first row has no flag), at a
small `--count` so that the scene is cheap and the frame is mostly the post chain. The occlusion also draws the scene's depth a second time, so
its cost grows with `--count`. The rows are run **interleaved** (round 1 of every row, then round 2, ...), so that the drift of the
machine hits every row alike, and a cell is the median over the rounds. The delta columns are the row minus the `none` row. The GPU time is
shown only when it is above 0 in every run of the row (the timestamps of some drivers are stale; the SDL GPU API has none): the uncapped
present makes the CPU wait for the GPU, so `frameMsP50` and `cpuMsP50` follow the GPU's time of a light scene. A backend this machine lacks is
`not available` (not a failure); a run that fails makes its cell `failed`, with the error on stderr, and the exit code 1. The table goes to
stdout (and `--out`), the progress to stderr. The numbers are of this machine, at the output size the lines say.
"""

import argparse
import json
import statistics
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import perf_baseline  # noqa: E402
import stress_frames  # noqa: E402

BACKENDS = stress_frames.BACKENDS_3D
SCENES = stress_frames.SCENES_3D
NONE_ROW = "none"
# The rows of the table: a label, the `--post` list and the `--ao` quality of the run (None: no flag). The first is the one the deltas are
# taken against.
ROWS = (
    (NONE_ROW, None, None),
    ("tonemap", "tonemap", None),
    ("tonemap+depth", "tonemap,depth", None),
    ("tonemap+normals", "tonemap,normals", None),
    ("tonemap+bloom", "tonemap,bloom", None),
    ("tonemap+fxaa", "tonemap,fxaa", None),
    ("tonemap+lut", "tonemap,lut", None),
    ("tonemap+vignette", "tonemap,vignette", None),
    ("tonemap+lut+vignette", "tonemap,lut,vignette", None),
    ("tonemap+dof", "tonemap,dof", None),
    ("tonemap+taa", "tonemap,taa", None),
    ("tonemap+motionblur", "tonemap,motionblur", None),
    ("tonemap+ssr", "tonemap,ssr", None),
    ("all", "all", None),
    ("tonemap+ao-low", "tonemap", "low"),
    ("tonemap+ao-medium", "tonemap", "medium"),
    ("tonemap+ao-high", "tonemap", "high"),
)
DEFAULT_COUNT = 200
DEFAULT_FRAMES = 300
DEFAULT_WARMUP = 30
DEFAULT_REPETITIONS = 5
NOT_AVAILABLE = "not available"
FAILED = "failed"
NO_VALUE = "-"


def median_of(lines: list[dict], key: str) -> float:
    return statistics.median(line[key] for line in lines)


def summarize(lines: list[dict]) -> dict:
    """The medians of one row's lines; `gpu` is None unless every line has a GPU time above 0."""
    gpu = [line["gpuMsP50"] for line in lines]
    return {
        "frame": median_of(lines, "frameMsP50"),
        "cpu": median_of(lines, "cpuMsP50"),
        "gpu": statistics.median(gpu) if all(value > 0 for value in gpu) else None,
    }


def run_rows(exe: Path, scene: str, backend: str, args: argparse.Namespace) -> tuple[dict[str, list[dict] | None], str | None]:
    """The lines of every row, interleaved by round: a row that failed in any round is None. A backend the machine lacks gives its reason instead."""
    lines: dict[str, list[dict] | None] = {label: [] for label, _, _ in ROWS}
    for repetition in range(args.repetitions):
        for label, post, ao in ROWS:
            print(f"stress_post: {scene} on {backend}: {label} (round {repetition + 1}/{args.repetitions})", file=sys.stderr, flush=True)
            argv = ["--exe", str(exe), "--scene", scene, "--backend", backend, "--count", str(args.count), "--frames", str(args.frames), "--warmup", str(args.warmup)]
            if post is not None:
                argv += ["--post", post]
            if ao is not None:
                argv += ["--ao", ao]
            try:
                line = json.loads(stress_frames.run(stress_frames.parse_args(argv)))
            except stress_frames.BackendUnavailable as unavailable:
                return {}, str(unavailable)
            except (stress_frames.StressRunError, stress_frames.AppLaunchError) as error:
                print(f"stress_post: {scene} on {backend}: {label}: {error}", file=sys.stderr)
                lines[label] = None
                continue
            if lines[label] is not None:
                lines[label].append(line)
    return lines, None


def number(value: float | None, digits: int = 2) -> str:
    return NO_VALUE if value is None else f"{value:.{digits}f}"


def delta(value: float | None, base: float | None) -> str:
    return NO_VALUE if value is None or base is None else f"{value - base:+.2f}"


def format_table(lines: dict[str, list[dict] | None]) -> list[str]:
    """The rows of one backend; a failed row has `failed` in its cells, and the deltas are `-` when the `none` row or the cell has no value."""
    summaries = {label: summarize(rows) if rows else None for label, rows in lines.items()}
    base = summaries.get(NONE_ROW)
    text = ["| row | frame ms | cpu ms | gpu ms | Δ frame | Δ cpu | Δ gpu |", "|---|---|---|---|---|---|---|"]
    for label, _, _ in ROWS:
        summary = summaries[label]
        if summary is None:
            text.append(f"| {label} | {FAILED} | {FAILED} | {FAILED} | {NO_VALUE} | {NO_VALUE} | {NO_VALUE} |")
            continue
        text.append(
            f"| {label} | {number(summary['frame'])} | {number(summary['cpu'])} | {number(summary['gpu'])} | "
            f"{delta(summary['frame'], base and base['frame'])} | {delta(summary['cpu'], base and base['cpu'])} | {delta(summary['gpu'], base and base['gpu'])} |"
        )
    return text


def output_size(lines: dict[str, list[dict] | None]) -> str | None:
    """`W x H` of the first line any row has, or None."""
    for rows in lines.values():
        if rows:
            return f"{rows[0]['outputWidth']} x {rows[0]['outputHeight']}"
    return None


def format_report(fingerprint: dict, scene: str, args: argparse.Namespace, results: dict[str, tuple[dict, str | None]]) -> str:
    sizes = {size for lines, _ in results.values() if (size := output_size(lines)) is not None}
    size_text = ", ".join(sorted(sizes)) if sizes else "unknown"
    text = [
        f"## BagiStress `{scene}`: the extra frame time of the post steps and the ambient occlusion",
        "",
        f"Machine: `{perf_baseline.machine_slug(fingerprint)}` `{json.dumps(fingerprint, sort_keys=True)}`.",
        f"Output {size_text}, count {args.count}, {args.frames} frames after {args.warmup} of warm-up, median of {args.repetitions} interleaved round(s). "
        "Deltas are against the `none` row, in ms per frame.",
    ]
    for backend, (lines, reason) in results.items():
        text += ["", f"### {backend}", ""]
        text += [f"{NOT_AVAILABLE}: {reason}"] if reason is not None else format_table(lines)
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


def parse_args(argv: list[str] | None = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--exe", required=True, help="the BagiStress executable (a Release build)")
    parser.add_argument("--scene", choices=SCENES, default="cubes", help="the 3D scene (default cubes)")
    parser.add_argument("--backends", type=name_list(BACKENDS), default=list(BACKENDS), help=f"comma-separated (default {','.join(BACKENDS)})")
    parser.add_argument("--count", type=int, default=DEFAULT_COUNT, help=f"objects of the scene (default {DEFAULT_COUNT}: few, so that the frame is mostly the post chain)")
    parser.add_argument("--frames", type=int, default=DEFAULT_FRAMES, help=f"measured frames of a run (default {DEFAULT_FRAMES})")
    parser.add_argument("--warmup", type=int, default=DEFAULT_WARMUP, help=f"frames before measuring (default {DEFAULT_WARMUP})")
    parser.add_argument("--repetitions", type=int, default=DEFAULT_REPETITIONS, help=f"interleaved rounds of every row, of which the median is taken (default {DEFAULT_REPETITIONS})")
    parser.add_argument("--out", help="also write the table into this file")
    args = parser.parse_args(argv)
    if args.repetitions < 1 or args.count < 1 or args.frames < 1 or args.warmup < 0:
        parser.error("--repetitions, --count and --frames must be at least 1 and --warmup at least 0")
    if not Path(args.exe).is_file():
        parser.error(f"no executable at {Path(args.exe).resolve()}")
    return args


def main() -> int:
    args = parse_args()
    exe = Path(args.exe).resolve()
    results = {backend: run_rows(exe, args.scene, backend, args) for backend in args.backends}
    report = format_report(perf_baseline.machine_fingerprint(), args.scene, args, results)
    print(report, end="")
    if args.out:
        Path(args.out).write_text(report, encoding="utf-8")
    failed = any(rows is None or (not rows and reason is None) for lines, reason in results.values() for rows in lines.values())
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
