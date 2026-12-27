#!/usr/bin/env python3
"""The streamed folders of a web page, end to end in a browser: the probe piece of BagiStress is downloaded and shown, leaves, is
downloaded again, and is a hole once its clip is gone from the served folder, and again with the clip back once the height map of
its terrain is gone.

    python tools/web/package.py build/web-debug/bin <dist> --app BagiStress
    $(python CI/scripts/setup_web_venv.py --python) tools/web/tests/web_stream_smoke.py --dist <dist>

The dist is a web Debug build's, the only one that dials the control bridge (.claude/rules/control-web-link.md). A copy of it is
served, so it is never changed. It needs a browser and a packaged page, so it is not a ctest and not a unittest.
Exit code: 0 passed, 1 failed, 77 skipped (no dist, no Playwright or no browser).
"""

import argparse
import os
import shutil
import sys
import tempfile
import time
from pathlib import Path

WEB_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(WEB_DIR.parent / "control"))
sys.path.insert(0, str(WEB_DIR))

from app_process import AppLaunchError, AppProcess, build_app_command, free_port  # noqa: E402
from bagi_control_client import BagiControlClient, ConnectionClosed, ControlError  # noqa: E402
from web_app import DIST_VARIABLE, EXIT_SKIPPED  # noqa: E402
from web_smoke import PAGE_NAME  # noqa: E402

EXIT_PASSED = 0
EXIT_FAILED = 1

# The fixtures of tools/stress: a node file that nests two, of which one names a clip and one the height map of a terrain
PIECE = "streamed/web_probe"
CLIP = "streamed/app/assets/streamed/web_probe.wav"  # as the dist holds it (tools/web/CLAUDE.md, "Streamed folders")
HEIGHT_MAP = "streamed/app/assets/streamed/web_probe.r16"

WORLD = "WorldStreamingComponent"
TRANSFORM = "TransformComponent"
LOAD_DISTANCE = 100.0
UNLOAD_MARGIN = 20.0
PIECE_RADIUS = 10.0
FAR_AWAY = 100.0 * LOAD_DISTANCE

LOADED = {"loaded": [0], "failed": [], "pending": 0}
GONE = {"loaded": [], "failed": [], "pending": 0}
HOLE = {"loaded": [], "failed": [0], "pending": 0}

START_TIMEOUT_SECONDS = 180.0  # a Debug page compiles for a while; also the limit of one control call
STATE_TIMEOUT_SECONDS = 60.0  # only ends a hung wait
POLL_SECONDS = 0.05
RELEASE_FRAMES = 30  # the files of a released piece leave the page in a later frame, once no load is pending

HOLE_MARK = "is a hole"
# What a healthy page logs here: the focus stands in the piece while it is downloaded, a headless browser without a WebGPU
# adapter draws with the fallback renderer, and the probe's terrain stands in a scene without a 3D camera
ALLOWED_PROBLEMS = ("which is not shown yet", "no WebGPU device", "drawing with the fallback", "no Camera3DComponent")


class Failed(Exception):
    pass


def renew(folder: Path) -> None:
    """Gives every file a new time, so that the browser asks the server again instead of answering from its own cache."""
    for file in folder.rglob("*"):
        if file.is_file():
            os.utime(file)


def wait_for(client: BagiControlClient, world: int, expected: dict, what: str) -> None:
    deadline = time.monotonic() + STATE_TIMEOUT_SECONDS
    while True:
        live = client.call("scene_get", {"node": world, "component": WORLD})["live"]
        state = {name: live[name] for name in expected}
        if state == expected:
            print(f"ok: {what}", flush=True)
            return
        if time.monotonic() > deadline:
            raise Failed(f"{what}: not reached in {STATE_TIMEOUT_SECONDS} s, the component says {live}")
        time.sleep(POLL_SECONDS)


def wait_frames(client: BagiControlClient, frames: int, what: str) -> None:
    end = client.call("status")["frame"] + frames
    deadline = time.monotonic() + STATE_TIMEOUT_SECONDS
    while client.call("status")["frame"] < end:
        if time.monotonic() > deadline:
            raise Failed(f"{what}: the page made no {frames} frames in {STATE_TIMEOUT_SECONDS} s")
        time.sleep(POLL_SECONDS)


def play(client: BagiControlClient, dist: Path, served: Path) -> None:
    # A page plays, so its nodes take names the program knows already (those of the stress scenes)
    focus = client.call("scene_add_node", {"name": "Field", "components": [{"type": TRANSFORM}]})["id"]
    component = {"type": WORLD, "pieces": [{"node": PIECE, "place": {"x": 0, "y": 0, "z": 0}, "radius": PIECE_RADIUS}],
                 "loadDistance": LOAD_DISTANCE, "unloadMargin": UNLOAD_MARGIN}
    world = client.call("scene_add_node", {"name": "Run", "components": [component]})["id"]

    def move(x: float) -> None:
        client.call("scene_set", {"node": focus, "component": TRANSFORM, "path": "x", "value": x})

    def leave(what: str) -> None:
        move(FAR_AWAY)
        wait_for(client, world, GONE, what)
        wait_frames(client, RELEASE_FRAMES, what)

    streamed = served / "streamed"
    renew(streamed)
    client.call("scene_set", {"node": world, "component": WORLD, "path": "focus", "value": focus})
    wait_for(client, world, LOADED, "the piece is downloaded and shown")
    leave("the piece leaves")

    renew(streamed)
    move(0.0)
    wait_for(client, world, LOADED, "the piece is shown again")
    leave("the piece leaves again")

    # A page that had kept the clip would show the piece
    (served / CLIP).unlink()
    renew(streamed)
    move(0.0)
    wait_for(client, world, HOLE, "without its clip on the server the piece is a hole, so the page had let the clip go")
    leave("the hole leaves")

    shutil.copy2(dist / CLIP, served / CLIP)
    (served / HEIGHT_MAP).unlink()
    renew(streamed)
    move(0.0)
    wait_for(client, world, HOLE, "without its height map on the server the piece is a hole, so the page had let the height map go")


def check_log(app: AppProcess) -> None:
    problems = app.log_problems()
    holes = []
    for file in (CLIP, HEIGHT_MAP):
        name = file.rsplit("/", 1)[1]
        named = [line for line in problems if HOLE_MARK in line and name in line]
        if len(named) != 1:
            raise Failed(f"one error names the hole and {name}, the log has {len(named)}: {named}")
        holes += named
    other = [line for line in problems if line not in holes and not any(allowed in line for allowed in ALLOWED_PROBLEMS)]
    if other:
        raise Failed("the page logged: " + " | ".join(other))


def run(dist: Path, work: Path) -> int:
    served = work / "dist"
    shutil.copytree(dist, served)
    for file in (CLIP, HEIGHT_MAP):
        if not (served / file).is_file():
            print(f"FAIL: {dist} has no {file}: not a packaged BagiStress page with its streamed folders", flush=True)
            return EXIT_FAILED

    port = free_port()
    command = [sys.executable, *build_app_command(WEB_DIR / "web_app.py", port, headless=True, manual_clock=False)]
    with AppProcess(command, env={**os.environ, DIST_VARIABLE: str(served)}) as app:
        try:
            client = app.connect(port, START_TIMEOUT_SECONDS)
        except AppLaunchError as error:
            skipped = app.exit_code == EXIT_SKIPPED
            print(f"{'SKIPPED' if skipped else 'FAIL'}: {error}", flush=True)
            app.stop(0)
            return EXIT_SKIPPED if skipped else EXIT_FAILED
        try:
            play(client, dist, served)
            client.call("quit")
            code = app.stop()
            if code != EXIT_PASSED:
                raise Failed(f"the page ended with {code} after quit")
            check_log(app)
        except (Failed, ControlError, ConnectionClosed, OSError) as error:
            app.stop(0)
            print(f"FAIL: {error}\n--- page log (tail) ---\n{app.log_tail()}", flush=True)
            return EXIT_FAILED
    print("PASS", flush=True)
    return EXIT_PASSED


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--dist", type=Path, required=True, help="a packaged web-debug page of BagiStress (tools/web/package.py)")
    dist = parser.parse_args().dist.resolve()
    if not (dist / PAGE_NAME).is_file():
        print(f"SKIPPED: {dist} has no {PAGE_NAME}", flush=True)
        return EXIT_SKIPPED
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as work:
        return run(dist, Path(work))


if __name__ == "__main__":
    sys.exit(main())
