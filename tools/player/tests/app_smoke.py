"""Smoke test of the macOS app of the editor (the ctest entry BagiEditorAppSmoke; tools/export/CLAUDE.md, "The macOS app").

    python tools/player/tests/app_smoke.py --exe build/macos-debug/bin/BagiPlayer     # makes the app from that build's manifest
    python tools/player/tests/app_smoke.py --app dist/BagiPlayer-app/BagiEngine.app   # takes an app that exists

The app runs as on a friend's Mac: started in `/`, with an empty PATH, no VULKAN_SDK and no Python, its per-user folders in a temp folder.
An older copy of the sample opens, is migrated and backed up, the app logs a newer release of a `file://` address, the MCP server answers
with its token, "New game" without a project makes one from a template of the bundle, that and a save leave the bundle byte for byte with
its signature intact, and in a hidden window the app draws over Metal. An app that exists is never written to: its copy gets the release address and is signed again. Exit codes as
tools/control/tests/smoke.py: 0 passed, 1 failed, 77 skipped (not macOS, no window session, no executable, a build without the editor).
"""

import argparse
import base64
import contextlib
import json
import os
import plistlib
import subprocess
import sys
import tempfile
import urllib.request
from collections.abc import Callable, Iterator
from pathlib import Path

ENGINE_DIR = Path(os.environ["BAGI_ENGINE_DIR"]) if "BAGI_ENGINE_DIR" in os.environ else Path(__file__).resolve().parents[3]
sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(ENGINE_DIR / "tools" / "export"))

import package_app  # noqa: E402
import package_desktop  # noqa: E402
import player_smoke  # noqa: E402  (also puts tools/control on the path)
from game_process import GameLaunchError, GameProcess, free_port  # noqa: E402
from png_reader import read_png  # noqa: E402
from smoke import EXIT_FAILED, EXIT_PASSED, EXIT_SKIPPED, MIN_SCREENSHOT_COLORS, SmokeFailure, check  # noqa: E402

NEWER_VERSION = "999.0.0"
RELEASE_LINK = "https://example.invalid/releases/latest"
RELEASE_LINE = f"Editor: Version {NEWER_VERSION} is available: {RELEASE_LINK}"
METAL_LINE = "SdlGpuRendererBackend: Initialized on metal"
EDITOR_RUN_MODE = "Editor"
POLLS = 200  # frames waited for the answer of the release address: curl reads a local file
TOOL_TIMEOUT_SECONDS = 300.0  # of the packaging's tools, a cold cook of the shaders included
MCP_TIMEOUT_SECONDS = 30.0
MCP_PROTOCOL = "2025-03-26"
SCREENSHOT_SIZE = 1280
# What a program keeps of the environment a person's Mac gives it; everything else, the developer's tools among it, is gone
KEPT_VARIABLES = ("HOME", "TMPDIR", "USER", "LOGNAME", "__CF_USER_TEXT_ENCODING")


class Skipped(Exception):
    pass


def has_window_session() -> bool:
    """Whether a window can be made: a shell of a remote login or a service has no window server."""
    result = subprocess.run(["/bin/launchctl", "managername"], capture_output=True, text=True)
    return result.stdout.strip() == "Aqua"


def tool(command: list[str], cwd: Path) -> int:
    print(f"$ {subprocess.list2cmdline(command)}", flush=True)
    return subprocess.run(command, cwd=cwd, timeout=TOOL_TIMEOUT_SECONDS).returncode


def make_app(exe: Path, work: Path, release_address: str) -> Path:
    """The app of the build that made `exe`, from the manifest of that build."""
    manifest = exe.parent.parent / "export" / f"{exe.name}.json"
    out = package_app.package(manifest, work / "package", project_dir=ENGINE_DIR, runner=tool, release_url=release_address)
    return out / package_app.BUNDLE_NAME


def copy_app(app: Path, work: Path, release_address: str) -> Path:
    """A copy of `app` that asks `release_address`: the given bundle stays as it is."""
    copy = work / "package" / app.name
    check(tool(["ditto", str(app), str(copy)], work) == 0, f"cannot copy {app}")
    config = copy / "Contents" / "Resources" / package_desktop.CONTENT_FOLDER / package_app.PLATFORM_FOLDER / "config"
    (config / package_app.RELEASE_CONFIG_NAME).write_text(f'<?xml version="1.0"?>\n<root url="{release_address}"/>\n', encoding="utf-8")
    check(tool(["codesign", "--force", "--sign", "-", str(copy)], work) == 0, f"cannot sign {copy}")
    return copy


def bundle_files(app: Path) -> dict[Path, bytes]:
    return {path: path.read_bytes() for path in app.rglob("*") if path.is_file()}


def check_sealed(app: Path, before: dict[Path, bytes], what: str) -> None:
    after = bundle_files(app)
    changed = sorted(str(path) for path in before.keys() | after.keys() if before.get(path) != after.get(path))
    check(not changed, f"{what} changed files of the app: {changed}")
    result = subprocess.run(["/usr/bin/codesign", "--verify", "--deep", "--strict", str(app)], capture_output=True, text=True)
    check(result.returncode == 0, f"the signature of the app does not verify after {what}: {result.stderr}")


def friend_environment(work: Path) -> None:
    """Leaves this process, whose environment its children take, with what a friend's Mac would give the app."""
    kept = {name: os.environ[name] for name in KEPT_VARIABLES if name in os.environ}
    os.environ.clear()
    os.environ.update(kept)
    os.environ["PATH"] = ""
    os.environ["BAGI_PYTHON"] = str(work / "no-python")
    os.environ["BAGI_PACKAGE_USER_DIR"] = str(work / "user")
    os.environ["BAGI_EDITOR_DIR"] = str(work / "editor")


@contextlib.contextmanager
def running(executable: Path, work: Path, flags: list[str]) -> Iterator[tuple]:
    """(client, process) of the app's editor with the control API, started where Finder starts a program. Quits it and reads its log
    when the block ends well: no line of a Warning or worse is allowed, and engine.log must lie in the user folder."""
    port = free_port()
    log = work / "user" / "engine.log"
    log.unlink(missing_ok=True)
    with GameProcess([str(executable), "--control", f"--control-port={port}", *flags], cwd=Path("/")) as process:
        client = process.connect(port)
        try:
            status = client.call("status")
            if status["runMode"] != EDITOR_RUN_MODE:
                raise Skipped(f"this build has no editor: it runs in the {status['runMode']} mode")
            yield client, process
            client.call("quit")
            code = process.stop()
            check(code == 0, f"the app exited with {code}:\n{process.log_tail()}")
            problems = process.log_problems()
            check(not problems, "the app logged:\n" + "\n".join(problems[:10]))
            check(log.is_file(), f"there is no {log}")
        except BaseException:
            print(f"--- log of the app (tail) ---\n{process.log_tail()}", flush=True)
            raise
        finally:
            client.close()
            process.stop(timeout=0)


def check_release_and_migration(executable: Path, work: Path) -> None:
    older = player_smoke.copy_sample(work / "older")
    originals = player_smoke.turn_back(older)
    with running(executable, work, ["--headless", "--manual-clock", f"--project={older}"]) as (client, process):
        player_smoke.check_migrated(client, older, originals)
        for _ in range(POLLS):
            if RELEASE_LINE in process.log_path.read_text(errors="replace"):
                break
            client.call("step", {"frames": 1})
        check(RELEASE_LINE in process.log_path.read_text(errors="replace"), f"the app did not log {RELEASE_LINE!r}")


def mcp_call(port: int, token: str, message: dict) -> dict:
    request = urllib.request.Request(f"http://127.0.0.1:{port}/mcp", data=json.dumps(message).encode(),
                                     headers={"Content-Type": "application/json", "Authorization": f"Bearer {token}"})
    # No proxy of the system stands between this and the loopback
    opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
    with opener.open(request, timeout=MCP_TIMEOUT_SECONDS) as answer:
        return json.loads(answer.read())


def check_mcp(executable: Path, work: Path) -> None:
    port = free_port()
    with running(executable, work, ["--headless", "--mcp", f"--mcp-port={port}"]) as (_client, _process):
        token = (work / "editor" / "mcp-token").read_text(encoding="utf-8").strip()
        opened = mcp_call(port, token, {"jsonrpc": "2.0", "id": 1, "method": "initialize",
                                        "params": {"protocolVersion": MCP_PROTOCOL, "capabilities": {},
                                                   "clientInfo": {"name": "app_smoke", "version": "1"}}})
        check("serverInfo" in opened.get("result", {}), f"initialize answered {opened}")
        listed = mcp_call(port, token, {"jsonrpc": "2.0", "id": 2, "method": "tools/list"})
        check(bool(listed.get("result", {}).get("tools")), f"tools/list answered {listed}")


def check_without_project(app: Path, executable: Path, work: Path) -> None:
    before = bundle_files(app)
    with running(executable, work, ["--headless", "--manual-clock"]) as (client, _process):
        client.call("step", {"frames": 2})
        player_smoke.check_new_game(client, work / "from-dialog")
        client.call("scene_set", {"node": "Message", "component": "UICanvasComponent", "path": "referenceWidth",
                                  "value": player_smoke.EDITED_WIDTH})
        saved = Path(client.call("scene_save")["file"])
        version = plistlib.loads((app / "Contents" / "Info.plist").read_bytes())["CFBundleShortVersionString"]
        expected = work / "user" / "no-project" / version / player_smoke.SCENE_CONFIG
        check(saved.resolve() == expected.resolve(), f"scene_save wrote {saved}, not {expected}")
        check(f'referenceWidth="{player_smoke.EDITED_WIDTH}"' in expected.read_text(encoding="utf-8"), f"{expected} does not hold the edit")
    check_sealed(app, before, "a new game and a save without a project")


def check_window(app: Path, executable: Path, work: Path, picture: Path | None) -> None:
    before = bundle_files(app)
    project = player_smoke.copy_sample(work / "window")
    with running(executable, work, ["--hidden-window", "--manual-clock", f"--project={project}"]) as (client, process):
        client.call("step", {"frames": 5})
        check(METAL_LINE in process.log_path.read_text(errors="replace"), f"the app's log has no line {METAL_LINE!r}")
        shot = client.call("screenshot", {"maxSize": SCREENSHOT_SIZE})
        png = base64.b64decode(shot["png_base64"])
        if picture:
            picture.write_bytes(png)
        colors = len(read_png(png).colors())
        check(colors >= MIN_SCREENSHOT_COLORS, f"the screenshot of the window has {colors} colours")
    check_sealed(app, before, "a run in a window")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument("--exe", type=Path, help="a built BagiPlayer with the editor: the app is made from its build")
    source.add_argument("--app", type=Path, help="an app that exists")
    parser.add_argument("--picture", type=Path, help="where to keep the screenshot of the window")
    args = parser.parse_args(argv)
    if sys.platform != "darwin":
        print("SKIPPED: a macOS app")
        return EXIT_SKIPPED
    if not has_window_session():
        print("SKIPPED: no window session")
        return EXIT_SKIPPED
    given = (args.app or args.exe).expanduser().resolve()
    if not given.exists():
        print(f"SKIPPED: there is no {given}")
        return EXIT_SKIPPED

    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as temp_dir:
        work = Path(temp_dir).resolve()  # the app answers with resolved paths, and /tmp of macOS is a link
        answer = work / "latest.json"
        answer.write_text(json.dumps({"version": NEWER_VERSION, "url": RELEASE_LINK}), encoding="utf-8")
        try:
            app = copy_app(given, work, answer.as_uri()) if args.app else make_app(given, work, answer.as_uri())
            info = plistlib.loads((app / "Contents" / "Info.plist").read_bytes())
            executable = app / "Contents" / "MacOS" / info["CFBundleExecutable"]
            picture = args.picture.resolve() if args.picture else None
            friend_environment(work)
            steps: list[tuple[str, Callable[[], None]]] = [
                ("older project and release", lambda: check_release_and_migration(executable, work)),
                ("MCP", lambda: check_mcp(executable, work)),
                ("without a project", lambda: check_without_project(app, executable, work)),
                ("window", lambda: check_window(app, executable, work, picture)),
            ]
            for name, step in steps:
                print(f"{name}: running", flush=True)
                step()
        except Skipped as reason:
            print(f"SKIPPED: {reason}")
            return EXIT_SKIPPED
        except (SmokeFailure, GameLaunchError, package_desktop.PackageError) as error:
            print(f"FAILED: {error}")
            return EXIT_FAILED
    print("PASSED")
    return EXIT_PASSED


if __name__ == "__main__":
    sys.exit(main())
