"""A run of BagiStress for the perf runner: the app measures itself, this script only steps it. Standard library only.

    python3 tools/perf/stress_frames.py --exe build/macos-release/bin/BagiStress --scene sprites --count 2000 --frames 3000
    python3 tools/perf/stress_frames.py --exe ... --scene ui --ramp
    python3 tools/perf/stress_frames.py --exe ... --scene physics --count 5000 --physics-mode settled --physics-threads 1
    python3 tools/perf/stress_frames.py --exe ... --scene physics3d --count 5000 --physics-shape mixed --physics-floor mesh
    python3 tools/perf/stress_frames.py --exe ... --scene sprites --count 2000 --frames 600 --trace trace.json

Starts the app `--headless --control --manual-clock` with the `--stress-*` flags (`tools/stress/CLAUDE.md`), steps it in chunks of
`--chunk` frames until it quits by itself (the fixed mode after its `--frames`, the ramp when the search is done), and prints **the
app's JSON line unchanged** and nothing else: the last line of its log that starts with `{`. The perf runner reads that line (a `json`
metric). The connection closing during a step is the normal end; every other end (no line, a non-zero exit code, the step bound, the
time limit) is an error with the end of the app's log on stderr and exit code 1. `--trace FILE` passes `--trace=FILE` to the app
(a profile build), recorded over the whole run: the warm-up is in the trace too.

`--backend sdl-gpu|sdl-gpu-api|vulkan` runs the app on that GPU backend in a hidden window (`--hidden-window --backend=<it>` instead of `--headless`;
`software`, the default, is the headless run). A machine without the backend cannot start the app, which logs `BACKEND_UNAVAILABLE_MARKER`
before it exits: that is not an error here but the line `skip: <the app's own words>` on stdout and exit code 77 (`EXIT_SKIPPED`), which
`perf.py` reports as a skipped benchmark. Any other early exit stays an error. `--no-batching` passes `--stress-no-batching`, `--budget-ms`
passes `--stress-budget-ms` (the frame time a `--ramp` holds; the app checks the value). `--sprite-size`, `--world`, `--churn` and `--mix`,
the loads of the `sprites` scene (`tools/stress/src/Stress/CLAUDE.md`; `--churn` of the `physics` scene and `--world` of `cubes` too), and `--physics-mode` and
`--physics-threads` of the `physics` scene, and `--physics-shape` and `--physics-floor` of `physics3d`, and `--decals` of `cubes` and `--terrain-layers` of `terrain`, are passed only when given and checked by the
app too. A run of `physics` or `physics3d` is stepped further: its scene is measured only once it is ready, which the ramp waits for at every step.

`--real-clock` leaves the app alone on its own clock: no `--manual-clock` and no steps, the script waits for the app to print its line and quit
(`--timeout`). `--scene ride` is refused without it: on the manual clock the streaming shows every piece in the update that wants it, so a run there
would measure another path.

`--scene cubes`, `crowd`, `vegetation`, `terrain` and `ride` are 3D, so they take `--backend vulkan` or `sdl-gpu-api` and are refused on the others (`--no-shadow` passes
`--stress-no-shadow`, `--no-culling` passes `--stress-no-culling`, `--lod` of `crowd` passes `--stress-lod`, `--post tonemap,bloom,...|all|depth|normals|motion` passes
`--stress-post=<it>`, the steps of the post chain the 3D scenes draw through; the app checks the order and the implied tonemap; `--ao low|medium|high` passes
`--stress-ao=<it>`, their ambient occlusion). An app that finds no 3D on a backend that should have it quits without a line, which is an error with its words.
"""

import argparse
import json
import re
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "control"))

from bagi_control_client import ConnectionClosed, ControlError  # noqa: E402
from app_process import BACKEND_UNAVAILABLE_MARKER, AppLaunchError, AppProcess, build_app_command, free_port  # noqa: E402

SCENES = ("sprites", "entities", "ui", "physics", "cubes", "crowd", "physics3d", "vegetation", "terrain", "ride")
SCENES_3D = ("cubes", "crowd", "vegetation", "terrain", "ride")
REAL_CLOCK_SCENES = ("ride",)  # measured with `--real-clock` only
STEPPED_SCENES = tuple(scene for scene in SCENES if scene not in REAL_CLOCK_SCENES)
STEPPED_SCENES_3D = tuple(scene for scene in SCENES_3D if scene not in REAL_CLOCK_SCENES)
BACKENDS = ("software", "sdl-gpu", "sdl-gpu-api", "vulkan")
BACKENDS_3D = ("sdl-gpu-api", "vulkan")
NO_3D_MARKER = "no measurement without 3D"  # the refusal of StressRunComponent
DEFAULT_BACKEND = "software"
LOG_PREFIX_RE = re.compile(r"^\[[^\]]*\]\s*\[[^\]]*\]\s*")  # "[Error] [12:00:00.000] "
EXIT_SKIPPED = 77  # the convention of the smokes (tools/control/CLAUDE.md); perf.py reads it
MEASURES = ("work", "cpu")
PHYSICS_MODES = ("settled", "shaken")
PHYSICS_SHAPES = ("sphere", "box", "capsule", "hull", "mixed")
PHYSICS_FLOORS = ("box", "mesh")
TERRAIN_LAYERS = ("off", "plain", "detiled")
POST_STEPS = ("tonemap", "bloom", "fxaa", "lut", "vignette", "dof", "taa", "motionblur", "ssr")  # the names of `--stress-post` (Stress/StressSettings.cpp); `all` is every one of them
POST_VIEWS = ("depth", "normals", "motion")  # the other names of the flag: a view replaces the picture, the app takes one at a time
AO_QUALITIES = ("low", "medium", "high")  # the values of `--stress-ao`
PHYSICS_SCENES = ("physics", "physics3d")
STEP_DT = 1.0 / 60.0
DEFAULT_CHUNK = 60  # frames per `step`: a second of game time
# The defaults of StressSettings (Stress/StressSettings.h): the bound of the steps needs warmup and frames even when the flags are not given
DEFAULT_COUNT = 2000
DEFAULT_FRAMES = 3000
DEFAULT_WARMUP = 120
DEFAULT_ATLASES = 4
DEFAULT_TIMEOUT_SECONDS = 600.0
# The game quits by itself after its last frame; the steps past the end of its run are slack for frames that are held or restart the warm-up
STEP_SLACK_FRAMES = 600
MAX_RAMP_FRAMES = 20000  # kMaxRampFrames of Stress/RampController.h: the game's own hard stop of a ramp
RAMP_STEP_FRAMES = 40  # kSettleFrames + kMeasureFrames: the frames of one step of a ramp
# kSettledReadySteps and kSettled3DReadySteps of Stress/Components/StressPhysics*Component.h: the longest a physics scene waits to be ready, a fixed step a frame here
PHYSICS_READY_FRAMES = 600
EXIT_WAIT_SECONDS = 10.0  # how long the game gets to exit after its connection closed


class StressRunError(Exception):
    """The run did not give a line; the message says why and carries the end of the app's log."""


class NoThreeD(StressRunError):
    """The app refused to measure a 3D scene: its renderer has no 3D."""


class BackendUnavailable(Exception):
    """The app could not start on the backend asked for; the message is the app's own line about it."""


def post_list(text: str) -> str:
    """An argparse type: a comma list of the post steps and views or `all`, as typed (the app takes any order)."""
    names = [name.strip() for name in text.split(",")]
    if not text or any(name not in (*POST_STEPS, *POST_VIEWS, "all") for name in names):
        raise argparse.ArgumentTypeError(f"takes a comma list of {', '.join((*POST_STEPS, *POST_VIEWS))} or all, not {text!r}")
    return ",".join(names)


def stress_flags(args: argparse.Namespace) -> list[str]:
    """The `--stress-*` flags of the app for these arguments. A ramp starts at its own count and ignores `--count`, `--frames` and `--warmup`."""
    flags = [f"--stress-scene={args.scene}", f"--stress-measure={args.measure}", f"--stress-atlases={args.atlases}"]
    if args.ramp:
        flags.append("--stress-ramp")
    else:
        flags += [f"--stress-count={args.count}", f"--stress-frames={args.frames}", f"--stress-warmup={args.warmup}"]
    if args.interleave:
        flags.append("--stress-interleave")
    if args.no_batching:
        flags.append("--stress-no-batching")
    if args.budget_ms is not None:
        flags.append(f"--stress-budget-ms={args.budget_ms}")
    if args.sprite_size is not None:
        flags.append(f"--stress-sprite-size={args.sprite_size}")
    if args.world is not None:
        flags.append(f"--stress-world={args.world}")
    if args.decals is not None:
        flags.append(f"--stress-decals={args.decals}")
    if args.churn is not None:
        flags.append(f"--stress-churn={args.churn}")
    if args.mix:
        flags.append("--stress-mix")
    if args.physics_mode is not None:
        flags.append(f"--stress-physics-mode={args.physics_mode}")
    if args.physics_threads is not None:
        flags.append(f"--stress-physics-threads={args.physics_threads}")
    if args.physics_shape is not None:
        flags.append(f"--stress-physics-shape={args.physics_shape}")
    if args.physics_floor is not None:
        flags.append(f"--stress-physics-floor={args.physics_floor}")
    if args.terrain_layers is not None:
        flags.append(f"--stress-terrain-layers={args.terrain_layers}")
    if args.no_shadow:
        flags.append("--stress-no-shadow")
    if args.no_culling:
        flags.append("--stress-no-culling")
    if args.lod:
        flags.append("--stress-lod")
    if args.post is not None:
        flags.append(f"--stress-post={args.post}")
    if args.ao is not None:
        flags.append(f"--stress-ao={args.ao}")
    if args.trace:
        flags.append(f"--trace={Path(args.trace).resolve()}")
    return flags


def app_command(exe: Path, port: int, args: argparse.Namespace) -> list[str]:
    """The software renderer is the headless run; a GPU backend needs a window, hidden so that nothing shows on the screen."""
    if args.backend == DEFAULT_BACKEND:
        return build_app_command(exe, port, manual_clock=not args.real_clock, extra=["--draw-steps", *stress_flags(args)])
    return build_app_command(exe, port, headless=False, manual_clock=not args.real_clock, extra=["--hidden-window", f"--backend={args.backend}", *stress_flags(args)])


def logged_line(log_path: Path, marker: str) -> str | None:
    """The app's first log line that holds `marker` (without its time stamp), or None."""
    try:
        text = log_path.read_text(encoding="utf-8", errors="replace")
    except OSError:
        return None
    for line in text.splitlines():
        if marker in line:
            return LOG_PREFIX_RE.sub("", line).strip()
    return None


def unavailable_reason(log_path: Path) -> str | None:
    """The app's line that says the backend cannot start on this machine, or None."""
    return logged_line(log_path, BACKEND_UNAVAILABLE_MARKER)


def step_bound(args: argparse.Namespace) -> int:
    """The most frames the script steps before it gives up: the app's own run, what it waits for outside of it and the slack."""
    run_frames = MAX_RAMP_FRAMES if args.ramp else args.warmup + args.frames
    if args.scene in PHYSICS_SCENES:
        # The waits are not among the ramp's frames: one at every step it can run
        run_frames += PHYSICS_READY_FRAMES * (MAX_RAMP_FRAMES // RAMP_STEP_FRAMES if args.ramp else 1)
    return run_frames + STEP_SLACK_FRAMES


def last_json_line(text: str) -> str | None:
    """The last line of `text` that starts with `{`, as it is (a log line starts with `[`), or None."""
    for line in reversed(text.splitlines()):
        if line.startswith("{"):
            return line
    return None


def read_line(log_path: Path) -> str | None:
    try:
        return last_json_line(log_path.read_text(encoding="utf-8", errors="replace"))
    except OSError:
        return None


def fail(app: AppProcess, reason: str) -> StressRunError:
    app.stop(EXIT_WAIT_SECONDS)  # nobody asked it to quit, so the longer limit of AppProcess would only be sat out
    return StressRunError(f"{reason}\n--- app log (tail) ---\n{app.log_tail()}")


def line_of_ended_app(app: AppProcess) -> str:
    """The line of an app that quit by itself; its exit code and the line are checked."""
    exit_code = app.stop(EXIT_WAIT_SECONDS)
    if exit_code != 0:
        raise fail(app, f"the app ended with exit code {exit_code}")
    line = read_line(app.log_path)
    if line is None:
        refusal = logged_line(app.log_path, NO_3D_MARKER)
        if refusal is not None:
            raise NoThreeD(refusal)
        raise fail(app, "the app quit without a JSON line")
    try:
        json.loads(line)
    except ValueError as error:
        raise fail(app, f"the app's last JSON line does not parse ({error}): {line[:200]}") from error
    return line


def run_on_real_clock(args: argparse.Namespace) -> str:
    """Nobody connects to the app: it runs, measures and quits by itself."""
    exe = Path(args.exe).resolve()
    with AppProcess(app_command(exe, free_port(), args), cwd=exe.parent) as app:
        app.wait_for_exit(args.timeout)
        if app.exit_code is None:
            app.stop(0)
            raise StressRunError(f"the app did not quit in {args.timeout:g} s\n--- app log (tail) ---\n{app.log_tail()}")
        if app.exit_code != 0:
            reason = unavailable_reason(app.log_path)
            if reason is not None:
                raise BackendUnavailable(reason)
        return line_of_ended_app(app)


def run(args: argparse.Namespace) -> str:
    """One run of the app on the clock `args` asks for; its line."""
    return run_on_real_clock(args) if args.real_clock else run_stepped(args)


def run_stepped(args: argparse.Namespace) -> str:
    exe = Path(args.exe).resolve()
    port = free_port()
    bound = step_bound(args)
    deadline = time.monotonic() + args.timeout
    with AppProcess(app_command(exe, port, args), cwd=exe.parent) as app:
        try:
            client = app.connect(port, timeout=args.timeout)  # also the limit of one step: a slow frame is not a dead app
        except AppLaunchError:
            reason = unavailable_reason(app.log_path)
            if reason is None:
                raise
            raise BackendUnavailable(reason) from None
        stepped = 0
        ended = False
        try:
            while not ended:
                if stepped >= bound:
                    raise fail(app, f"the app did not quit in {stepped} stepped frames")
                if time.monotonic() > deadline:
                    raise fail(app, f"the app did not quit in {args.timeout:g} s")
                try:
                    client.call("step", {"frames": args.chunk, "dt": STEP_DT})
                    stepped += args.chunk
                except TimeoutError as error:
                    raise fail(app, f"a step of {args.chunk} frames did not answer in {args.timeout:g} s") from error
                except (ConnectionClosed, OSError):
                    ended = True  # the game quit during the step
                except ControlError as error:
                    ended = True  # a control error ends the run too; the exit code and the line decide below, the text is kept for the log
                    print(f"stress_frames: the step answered with a control error: {error}", file=sys.stderr)
        finally:
            client.close()
        return line_of_ended_app(app)


def parse_args(argv: list[str] | None = None) -> argparse.Namespace:
    """The arguments of a run, checked; a wrong one ends the program as argparse does."""
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--exe", required=True, help="the BagiStress executable")
    parser.add_argument("--scene", choices=SCENES, default="sprites", help="the scene (default sprites)")
    parser.add_argument("--count", type=int, default=DEFAULT_COUNT, help=f"objects in a fixed run (default {DEFAULT_COUNT})")
    parser.add_argument("--frames", type=int, default=DEFAULT_FRAMES, help=f"measured frames of a fixed run (default {DEFAULT_FRAMES})")
    parser.add_argument("--warmup", type=int, default=DEFAULT_WARMUP, help=f"frames before measuring (default {DEFAULT_WARMUP})")
    parser.add_argument("--ramp", action="store_true", help="find the largest count whose frames fit the budget instead of a fixed run")
    parser.add_argument("--measure", choices=MEASURES, default="work", help="the number the ramp budgets: workMs or the whole cpuMs (default work)")
    parser.add_argument("--budget-ms", help="the frame time in ms the ramp holds (the app's default: 16.6, a frame of 60 fps)")
    parser.add_argument("--interleave", action="store_true", help="change the atlas and the blend mode on every sprite (the worst case)")
    parser.add_argument("--atlases", type=int, default=DEFAULT_ATLASES, help=f"atlases of the sprites scene (default {DEFAULT_ATLASES})")
    parser.add_argument("--backend", choices=BACKENDS, default=DEFAULT_BACKEND, help="the renderer: software (headless, default) or a GPU backend in a hidden window; a machine without it skips")
    parser.add_argument("--no-batching", action="store_true", help="turn the 2D batcher off for the run (--stress-no-batching)")
    parser.add_argument("--sprite-size", help="the side of every sprite of the sprites scene (the app's default: 16..48 by sprite)")
    parser.add_argument("--world", help="views per side of the field of the sprites scene, with an emulated camera, and of the cubes scene (the app's default: 1)")
    parser.add_argument("--churn", help="objects replaced by new ones every frame in the sprites scene, every fixed step in the physics scenes (the app's default: none)")
    parser.add_argument("--decals", help="decals laid in a grid on the floor of the cubes scene, most of a large count off screen (the app's default: none)")
    parser.add_argument("--mix", action="store_true", help="make the objects of the sprites scene sprites, texts, shapes and particle emitters on several layers")
    parser.add_argument("--physics-mode", choices=PHYSICS_MODES, help="what the balls of the physics scenes do (the app's default: shaken)")
    parser.add_argument("--physics-threads", help="threads of the physics world of the physics scenes (the app's default: the engine's setting)")
    parser.add_argument("--physics-shape", choices=PHYSICS_SHAPES, help="the shape of the objects of the physics3d scene (the app's default: sphere)")
    parser.add_argument("--physics-floor", choices=PHYSICS_FLOORS, help="what the floor of the physics3d scene is made of (the app's default: box)")
    parser.add_argument("--terrain-layers", choices=TERRAIN_LAYERS, help="what the tiles of the terrain scene are drawn with (--stress-terrain-layers; the app's default: off)")
    parser.add_argument("--no-shadow", action="store_true", help="draw a 3D scene without its shadow map (--stress-no-shadow)")
    parser.add_argument("--no-culling", action="store_true", help="draw what is out of a 3D scene's view too (--stress-no-culling)")
    parser.add_argument("--lod", action="store_true", help="show the figure of the crowd scene with its levels of detail (--stress-lod)")
    parser.add_argument("--post", type=post_list, help="draw a 3D scene through these steps of the post chain: tonemap,bloom,fxaa,lut,vignette,dof,taa,motionblur,ssr or all, or a view: depth, normals, motion (--stress-post)")
    parser.add_argument("--ao", choices=AO_QUALITIES, help="draw a 3D scene with an ambient occlusion of this quality (--stress-ao)")
    parser.add_argument("--real-clock", action="store_true", help=f"let the app run on its own clock instead of stepping it; {', '.join(REAL_CLOCK_SCENES)} is measured only so")
    parser.add_argument("--chunk", type=int, default=DEFAULT_CHUNK, help=f"frames per step (default {DEFAULT_CHUNK})")
    parser.add_argument("--timeout", type=float, default=DEFAULT_TIMEOUT_SECONDS, help=f"seconds the whole run may take (default {DEFAULT_TIMEOUT_SECONDS:g})")
    parser.add_argument("--trace", help="record a Chrome trace into this file (a profile build)")
    args = parser.parse_args(argv)
    if args.chunk < 1 or args.frames < 1 or args.warmup < 0 or args.count < 1 or args.timeout <= 0:
        parser.error("--chunk, --frames and --count must be at least 1, --warmup at least 0 and --timeout positive")
    if args.scene in SCENES_3D and args.backend not in BACKENDS_3D:
        parser.error(f"--scene {args.scene} is 3D and --backend {args.backend} has none: take --backend {' or '.join(BACKENDS_3D)}")
    if args.scene in REAL_CLOCK_SCENES and not args.real_clock:
        parser.error(f"--scene {args.scene} is measured with --real-clock: on the manual clock its world is loaded in the update that wants it")
    return args


def main() -> int:
    args = parse_args()
    try:
        print(run(args))
    except BackendUnavailable as skipped:
        print(f"skip: {skipped}")
        return EXIT_SKIPPED
    except (StressRunError, AppLaunchError) as error:
        print(f"stress_frames: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
