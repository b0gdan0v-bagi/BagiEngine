"""Smoke test of the macOS app of a game, on BagiDemo (ctest BagiDemoAppSmoke); tools/export/CLAUDE.md, "An app's macOS app".

    python tools/demo/tests/demo_app_smoke.py --exe build/macos-debug/bin/BagiDemo      # makes the app from that build's manifest
    python tools/demo/tests/demo_app_smoke.py --app dist/BagiDemo-app/BagiDemo.app      # takes an app that exists, on a copy

The app is made with cooked config, which a release ships, and runs as on another person's Mac: from `/`, with an empty PATH, no
VULKAN_SDK and no Vulkan driver, and its per-user folder in a temp folder. It starts in the Play mode, draws over Metal in a hidden window, shows the 3D
physics scene and goes back, logs no Warning or Error, and leaves the bundle as it was, its signature intact.
Exit codes as tools/control/tests/smoke.py: 0 passed, 1 failed, 77 skipped (not macOS, no window session, no executable).
"""

import argparse
import base64
import os
import sys
import tempfile
from pathlib import Path

ENGINE_DIR = Path(os.environ["BAGI_ENGINE_DIR"]) if "BAGI_ENGINE_DIR" in os.environ else Path(__file__).resolve().parents[3]
sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(ENGINE_DIR / "tools" / "player" / "tests"))

import app_smoke  # noqa: E402  (also puts tools/control and tools/export on the path)
import demo_smoke  # noqa: E402
import package_app  # noqa: E402
import package_desktop  # noqa: E402
from bagi_control_client import BagiControlClient  # noqa: E402
from app_process import AppLaunchError  # noqa: E402
from png_reader import read_png  # noqa: E402
from smoke import EXIT_FAILED, EXIT_PASSED, EXIT_SKIPPED, MIN_SCREENSHOT_COLORS, SmokeFailure, check  # noqa: E402

PLAY_RUN_MODE = "Play"
# Frames after a switch of scenes: the scene builds its world and loads its models
SCENE_FRAMES = 30


def make_app(exe: Path, work: Path) -> app_smoke.Package:
    """The app of the build that made `exe`, from the manifest of that build."""
    out = work / "package"
    manifest = exe.parent.parent / "export" / f"{exe.name}.json"
    package_app.package(manifest, out, project_dir=ENGINE_DIR, runner=app_smoke.tool, play=True, release=True)
    return app_smoke.bundle_of(out / f"{exe.name}.app")


def copy_app(given: Path, work: Path) -> app_smoke.Package:
    copy = work / "package" / given.name
    check(app_smoke.tool(["ditto", str(given), str(copy)], work) == 0, f"cannot copy {given}")
    return app_smoke.bundle_of(copy)


def show(client: BagiControlClient, scene: str, element: str) -> None:
    client.call("perform_action", {"type": "switch_scene", "scene": scene})
    client.call("step", {"frames": SCENE_FRAMES})
    demo_smoke.check_shown(client, scene, element)


def check_game(package: app_smoke.Package, work: Path, picture: Path | None) -> None:
    before = app_smoke.package_files(package)
    with app_smoke.running(package, work, ["--hidden-window", "--manual-clock"], run_mode=PLAY_RUN_MODE) as (client, process):
        client.call("step", {"frames": 5})
        check(app_smoke.METAL_LINE in process.log_path.read_text(errors="replace"), f"the app's log has no line {app_smoke.METAL_LINE!r}")
        show(client, demo_smoke.PHYSICS_3D_SCENE, demo_smoke.PHYSICS_3D_BUTTON)
        shot = client.call("screenshot", {"maxSize": app_smoke.SCREENSHOT_SIZE})
        png = base64.b64decode(shot["png_base64"])
        if picture:
            picture.write_bytes(png)
        colors = len(read_png(png).colors())
        check(colors >= MIN_SCREENSHOT_COLORS, f"the screenshot of {demo_smoke.PHYSICS_3D_SCENE} has {colors} colours")
        show(client, demo_smoke.DEMO_SCENE, demo_smoke.DEMO_BUTTON)
    app_smoke.check_untouched(package, before, "a run of the game")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument("--exe", type=Path, help="a built BagiDemo: the app is made from its build")
    source.add_argument("--app", type=Path, help="an app of the game that exists")
    parser.add_argument("--picture", type=Path, help="where to keep the screenshot of the 3D scene")
    args = parser.parse_args(argv)
    given = (args.app or args.exe).expanduser().resolve()
    if not given.exists():
        print(f"SKIPPED: there is no {given}")
        return EXIT_SKIPPED
    if sys.platform != "darwin":
        print("SKIPPED: a macOS app")
        return EXIT_SKIPPED
    if not app_smoke.has_window_session():
        print("SKIPPED: no window session")
        return EXIT_SKIPPED

    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as temp_dir:
        work = Path(temp_dir).resolve()  # the app answers with resolved paths, and /tmp of macOS is a link
        try:
            package = copy_app(given, work) if args.app else make_app(given, work)
            picture = args.picture.resolve() if args.picture else None
            app_smoke.friend_environment(work)
            check_game(package, work, picture)
        except app_smoke.Skipped as reason:
            print(f"SKIPPED: {reason}")
            return EXIT_SKIPPED
        except (SmokeFailure, AppLaunchError, package_desktop.PackageError) as error:
            print(f"FAILED: {error}")
            return EXIT_FAILED
    print("PASSED")
    return EXIT_PASSED


if __name__ == "__main__":
    sys.exit(main())
