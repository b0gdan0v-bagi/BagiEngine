"""Smoke test of a package of the editor: the macOS app (ctest BagiEditorAppSmoke), the same app made with `--chat` as the pipeline
`macos` makes it (BagiEditorChatAppSmoke) and the flat folder of the Windows package (BagiEditorFlatAppSmoke); tools/export/CLAUDE.md,
"The macOS app" and "The Windows package". And of the macOS app of a project folder of data, made by the script (ctest
BagiPlayerProjectAppSmoke; "A project's app") or by the Export button of the editor's app (BagiEditorExportSmoke). Only the app of
the button logs that it has no Ctrl+Shift+E or Ctrl+Shift+P.

    python tools/player/tests/app_smoke.py --exe build/macos-debug/bin/BagiPlayer          # makes the app from that build's manifest
    python tools/player/tests/app_smoke.py --chat --exe build/macos-debug/bin/BagiPlayer   # the app of --chat: Chat workspace, nothing connected
    python tools/player/tests/app_smoke.py --flat --exe build/macos-debug/bin/BagiPlayer   # makes the Windows layout from it
    python tools/player/tests/app_smoke.py --project-app --exe build/macos-debug/bin/BagiPlayer   # an app of a copy of the sample
    python tools/player/tests/app_smoke.py --editor-export --exe build/macos-debug/bin/BagiPlayer   # the same app, exported in the editor
    python tools/player/tests/app_smoke.py --app dist/BagiPlayer-app/BagiEngine.app        # takes an app that exists
    python tools/player/tests/app_smoke.py --app dist/BagiPlayer-app/BagiEngine            # and a package made on Windows

The package runs as on a friend's machine: started where a double click starts it (`/` for the app, the package's own folder for the flat
one), with an empty PATH, no VULKAN_SDK and no Python, its per-user folders in a temp folder. An older copy of the sample opens, is
migrated and backed up, the program logs a newer release of a `file://` address, the MCP server answers with its token, "New app"
without a project makes one from a template of the package, that and a save leave the package byte for byte (the app with its signature
intact), and the app draws over Metal in a hidden window. The app made with `--chat` is not clicked at all: it must open the Chat workspace
of the Desktop layout with no MCP server listening. A package that exists is never written to: its copy gets the release address.

The app of `--project-app` is made from an older copy of the sample and started with no flag that names the project: it plays under the
name and on the start scene of the manifest, switches scenes, keeps a script's value and its log in the per-user folder and draws over
Metal, while the source folder and the bundle stay byte for byte. `--editor-export` checks the same of the app that the editor's own app
makes of that project with `export.start`, on the friend's machine too, and that the editor's package stays byte for byte. It then
exports the same project as its web page, from a made-up web player that the editor's app was given, and fetches the page from
the server of `export.run`; no browser plays it (tools/web/tests/project_page_smoke.py). Last it exports the APK, from a made-up
ready Android player: its signature, bundle and manifest are read back and the key the editor made, in a temp folder, is read as the
script reads it; no phone runs it.
Exit codes as tools/control/tests/smoke.py: 0 passed, 1 failed, 77 skipped (the app without macOS or a window session, no executable, a
build without the editor).
"""

import argparse
import base64
import contextlib
import functools
import json
import os
import platform
import plistlib
import shutil
import subprocess
import sys
import tempfile
import time
import urllib.request
import zipfile
from collections.abc import Callable, Iterator
from dataclasses import dataclass
from pathlib import Path

ENGINE_DIR = Path(os.environ["BAGI_ENGINE_DIR"]) if "BAGI_ENGINE_DIR" in os.environ else Path(__file__).resolve().parents[3]
sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(ENGINE_DIR / "tools" / "export"))
sys.path.insert(0, str(ENGINE_DIR / "tools" / "export" / "tests"))  # apk_verifier.py
sys.path.insert(0, str(ENGINE_DIR / "tools" / "web"))

import android_manifest  # noqa: E402
import android_player  # noqa: E402  (also puts tools/mobile on the path)
import android_signing  # noqa: E402
import apk_verifier  # noqa: E402
import data_project  # noqa: E402
import package as web_packager  # noqa: E402
import package_app  # noqa: E402
import package_desktop  # noqa: E402
import package_windows  # noqa: E402
import player_smoke  # noqa: E402  (also puts tools/control on the path)
import rsa_key  # noqa: E402
import scenes  # noqa: E402
import web_project  # noqa: E402
from app_process import AppLaunchError, free_port, launch_app  # noqa: E402
from png_reader import read_png  # noqa: E402
from smoke import EXIT_FAILED, EXIT_PASSED, EXIT_SKIPPED, MIN_SCREENSHOT_COLORS, SmokeFailure, check  # noqa: E402

NEWER_VERSION = "999.0.0"
RELEASE_LINK = "https://example.invalid/releases/latest"
RELEASE_LINE = f"Editor: Version {NEWER_VERSION} is available: {RELEASE_LINK}"
METAL_LINE = "SdlGpuRendererBackend: Initialized on metal"
EDITOR_RUN_MODE = "Editor"
PLAY_RUN_MODE = "Play"
# Neither the sample's name nor its first scene, so that only reading the manifest answers with them
PROJECT_APP_NAME = "Проба: игра"
PROJECT_APP_SCENE = "Level"
STORE_LINE = 'bagi.store.set("smoke", true)'
CHAT_WORKSPACE_LINE = "Editor workspace: Chat"
DESKTOP_LAYOUT_LINE = "Editor layout: Desktop"
NO_SWITCH_LINE = "Run mode: no Ctrl+Shift+E or Ctrl+Shift+P in this package"
CHAT_STARTUP_FRAMES = 10  # enough frames for anything that would start the MCP server by itself
POLLS = 200  # frames waited for the answer of the release address: curl reads a local file
TOOL_TIMEOUT_SECONDS = 300.0  # of the packaging's tools, a cold cook of the shaders included
MCP_TIMEOUT_SECONDS = 120.0  # ends a hung editor only: the server answers once its own wait is over
MCP_PROTOCOL = "2025-03-26"
EXPORT_TIMEOUT_SECONDS = 180.0  # of the editor's own export: the copy, the signing and the zip
FETCH_TIMEOUT_SECONDS = 30.0
# A made-up build of the web player: the editor only copies and fills its page, so the smoke needs no Emscripten
PLAYER_BUILD = {".html": b"<!doctype html><html><head><title>BagiEngine</title></head><body></body></html>",
                ".js": b"// the loader of the page\n", ".wasm": b"\0asm the program"}
# A made-up ready Android player around the manifest the tests of the rewrite use: the editor only reads and packs its files
PLAYER_MANIFEST = ENGINE_DIR / "tools" / "export" / "tests" / "android_manifest.bin"
PLAYER_ABI = "arm64-v8a"
PLAYER_LIBRARY = f"lib/{PLAYER_ABI}/lib{data_project.PLAYER_TARGET}.so"
ANDROID_PARTS = {"apk/resources.arsc": b"table", "apk/classes.dex": b"dex", f"apk/{PLAYER_LIBRARY}": b"library",
                 "apk/assets/THIRD_PARTY_NOTICES.txt": b"notices", "apk/res/mipmap-mdpi-v4/ic_launcher.png": b"icon",
                 "engine/config/Game.xml": b"engine", "engine/mobile/config/ApplicationConfig.xml": b"phone",
                 "shaders/Lit.shaderbin": b"shader"}
BUNDLE = "assets/bagi/"
JOB_WAIT_SECONDS = 10  # of one job_status, well inside the time the client waits for an answer
SCREENSHOT_SIZE = 1280
STAND_IN_PROJECT = "Sent from elsewhere"  # the one build of `stand_in_bagi_ci`
STAND_IN_SENT_BUILD = 2  # what its `put` answers
# What a program keeps of the environment a person's machine gives it (macOS, then what Windows needs to run at all); everything
# else, the developer's tools among it, is gone
KEPT_VARIABLES = ("HOME", "TMPDIR", "USER", "LOGNAME", "__CF_USER_TEXT_ENCODING",
                  "SystemRoot", "SystemDrive", "windir", "TEMP", "TMP", "USERPROFILE", "APPDATA", "LOCALAPPDATA")


class Skipped(Exception):
    pass


@dataclass(frozen=True)
class Package:
    root: Path  # what no run may write: the bundle or the package folder
    executable: Path
    content: Path
    version: str
    start_folder: Path  # the working folder a double click gives the program
    bundle: bool  # a macOS app: signed, and drawing over Metal


def has_window_session() -> bool:
    """Whether a window can be made: a shell of a remote login or a service has no window server."""
    result = subprocess.run(["/bin/launchctl", "managername"], capture_output=True, text=True)
    return result.stdout.strip() == "Aqua"


def tool(command: list[str], cwd: Path) -> int:
    print(f"$ {subprocess.list2cmdline(command)}", flush=True)
    return subprocess.run(command, cwd=cwd, timeout=TOOL_TIMEOUT_SECONDS).returncode


def bundle_of(app: Path) -> Package:
    info = plistlib.loads((app / "Contents" / "Info.plist").read_bytes())
    return Package(app, app / "Contents" / "MacOS" / info["CFBundleExecutable"], app / "Contents" / "Resources" / package_desktop.CONTENT_FOLDER,
                   info["CFBundleShortVersionString"], Path("/"), bundle=True)


def packaged_version(folder: Path) -> str:
    """The version the flat package `folder` was made at, which its zip beside it names; the checkout's without a zip."""
    pattern = package_windows.zip_name("*")
    zips = sorted(path.name for path in folder.parent.glob(pattern))
    check(len(zips) <= 1, f"{folder.parent} holds several zips, so the version of {folder.name} is not known: {', '.join(zips)}")
    if not zips:
        return package_app.engine_version(ENGINE_DIR)
    prefix, suffix = pattern.split("*")
    return zips[0].removeprefix(prefix).removesuffix(suffix)


def flat_of(folder: Path, version: str) -> Package:
    lines = (folder / package_desktop.MARKER_NAME).read_text(encoding="utf-8").splitlines()
    check(lines[1:2] == [package_app.EDITOR_LINE], f"{folder} is no package of the editor")
    return Package(folder, folder / lines[0], folder / package_desktop.CONTENT_FOLDER, version, folder,
                   bundle=False)


def make_player_page(work: Path) -> Path:
    """The page of the player that an editor's app carries, as `package.py` writes it, from a made-up build."""
    build, page = work / "player-build", work / "player-page"
    build.mkdir()
    for suffix, content in PLAYER_BUILD.items():
        (build / f"{data_project.PLAYER_TARGET}{suffix}").write_bytes(content)
    web_packager.package(build, page, data_project.PLAYER_TARGET, brotli_module=None, threads=False, compressed=False)
    return page


def make_android_player(work: Path) -> Path:
    """The file `export.py android-player` makes, of made-up parts."""
    path = work / "android-player.zip"
    info = {"format": android_player.FORMAT, "version": package_app.engine_version(ENGINE_DIR),
            "commit": android_player.engine_commit(ENGINE_DIR), "target": data_project.PLAYER_TARGET, "abi": PLAYER_ABI, "minSdk": 26}
    with zipfile.ZipFile(path, "w") as archive:
        archive.writestr(android_player.INFO_ENTRY, json.dumps(info))
        archive.writestr("apk/AndroidManifest.xml", PLAYER_MANIFEST.read_bytes())
        for name, content in ANDROID_PARTS.items():
            archive.writestr(name, content)
    return path


def make_package(exe: Path, work: Path, release_address: str, flat: bool, chat: bool = False, web_player: Path | None = None,
                 ready_player: Path | None = None) -> Package:
    """The package of the build that made `exe`, from the manifest of that build."""
    manifest = exe.parent.parent / "export" / f"{exe.name.removesuffix('.exe')}.json"
    out = work / "package"
    if flat:
        # No import is reported: a developer's build loads the compiler's runtime, which only a release must not
        package_windows.package(manifest, out, project_dir=ENGINE_DIR, runner=tool, imports=lambda _binary: [],
                                release_url=release_address)
        return flat_of(out / package_windows.APP_FOLDER, packaged_version(out / package_windows.APP_FOLDER))
    carried = functools.partial(android_player.unpack, android_player.read(ready_player, ENGINE_DIR)) if ready_player else None
    package_app.package(manifest, out, project_dir=ENGINE_DIR, runner=tool, release_url=release_address, chat=chat, web_player=web_player,
                        android_player=carried)
    return bundle_of(out / package_app.BUNDLE_NAME)


def make_source_project(work: Path) -> Path:
    """An older copy of the sample with its own name and start scene, whose level's script keeps a value."""
    project = player_smoke.copy_sample(work / "source")
    player_smoke.turn_back(project)
    edits = ((package_app.PROJECT_MANIFEST, 'name="Sample" startScene="Menu"', f'name="{PROJECT_APP_NAME}" startScene="{PROJECT_APP_SCENE}"'),
             (player_smoke.SCRIPT, "function Level:start()\n", f"function Level:start()\n    {STORE_LINE}\n"))
    for relative, old, new in edits:
        path = project / relative
        text = path.read_text(encoding="utf-8")
        check(old in text, f"{relative} of the sample has no {old!r} to change")
        path.write_text(text.replace(old, new), encoding="utf-8")
    return project


def make_project_app(exe: Path, project: Path, work: Path) -> Package:
    """The app `export.py --project` makes of `project` in a release, from the manifest of the build that made `exe`."""
    manifest = exe.parent.parent / "export" / f"{exe.name}.json"
    read = data_project.read_project(project)
    out = data_project.package(read, manifest, work / "package", release=True, runner=tool)
    return bundle_of(out / f"{read.name}.app")


def copy_package(given: Path, work: Path, release_address: str) -> Package:
    """A copy of the package `given` that asks `release_address`: the given one stays as it is."""
    copy = work / "package" / given.name
    flat = (given / package_desktop.MARKER_NAME).is_file()
    if flat:
        shutil.copytree(given, copy)
    else:
        check(tool(["ditto", str(given), str(copy)], work) == 0, f"cannot copy {given}")
    package = flat_of(copy, packaged_version(given)) if flat else bundle_of(copy)
    config = package.content / package_app.PLATFORM_FOLDER / "config"
    (config / package_app.RELEASE_CONFIG_NAME).write_text(package_app.release_config_text(release_address), encoding="utf-8")
    if package.bundle:
        check(tool(["codesign", "--force", "--sign", "-", str(copy)], work) == 0, f"cannot sign {copy}")
    return package


def files_under(folder: Path) -> dict[Path, bytes]:
    return {path: path.read_bytes() for path in folder.rglob("*") if path.is_file()}


def package_files(package: Package) -> dict[Path, bytes]:
    return files_under(package.root)


def check_untouched(package: Package, before: dict[Path, bytes], what: str) -> None:
    after = package_files(package)
    changed = sorted(str(path) for path in before.keys() | after.keys() if before.get(path) != after.get(path))
    check(not changed, f"{what} changed files of the package: {changed}")
    if package.bundle:
        result = subprocess.run(["/usr/bin/codesign", "--verify", "--deep", "--strict", str(package.root)], capture_output=True, text=True)
        check(result.returncode == 0, f"the signature of the app does not verify after {what}: {result.stderr}")


def stand_in_bagi_ci(work: Path) -> str:
    """What BAGI_CI names, so that no editor of a smoke reaches the person's own `bagi-ci` and artifacts: a script that answers `builds` with
    one project and takes a `put` without sending anything, and on Windows, which runs no script as a program, a path with no file."""
    program = work / "bagi-ci"
    if os.name != "nt":
        build = {"id": 1, "project": STAND_IN_PROJECT, "kind": "project", "file": "project.zip", "sha256": "0" * 64, "note": "",
                 "machine": "stand-in", "madeAt": "2026-01-01T00:00:00Z", "size": 1, "platform": None, "engineVersion": None,
                 "contentVersion": None}
        report = json.dumps({"ok": True, "builds": [build], "page": None})
        # A later id of the same project with the same time: the sent folder then reads as the same as in artifacts
        put = json.dumps({"ok": True, "builds": [{**build, "id": STAND_IN_SENT_BUILD, "path": "project.zip", "status": "sent"}], "page": None})
        program.write_text("#!/bin/sh\n"
                           'case "$1" in\n'
                           f"builds) echo '{report}' ;;\n"
                           f"put) echo '[1/1] project.zip 100%' >&2; echo '{put}' ;;\n"
                           "*) echo 'the stand-in only lists and takes' >&2; exit 2 ;;\n"
                           "esac\n", encoding="utf-8")
        program.chmod(0o755)
    return str(program)


def friend_environment(work: Path) -> None:
    """Leaves this process, whose environment its children take, with what a friend's machine would give the program."""
    kept = {name: os.environ[name] for name in KEPT_VARIABLES if name in os.environ}
    os.environ.clear()
    os.environ.update(kept)
    os.environ["PATH"] = ""
    os.environ["BAGI_PYTHON"] = str(work / "no-python")
    os.environ["BAGI_ADB"] = str(work / "no-adb")  # an export to a device must never reach the machine's adb
    os.environ["BAGI_PACKAGE_USER_DIR"] = str(work / "user")
    os.environ["BAGI_EDITOR_DIR"] = str(work / "editor")
    os.environ["BAGI_CI"] = stand_in_bagi_ci(work)
    os.environ[android_signing.KEY_DIR_VARIABLE] = str(work / "keys")  # an export of an APK must never meet the person's key
    # What a Mac without MoltenVK or the Vulkan SDK sees: the loader is there, no driver is. A json that lists none leaves SDL without
    # "VK_KHR_surface". A window asked with SDL_WINDOW_VULKAN is then made again without it after a Warning (SDLMainWindow), which the
    # check of the log refuses: so the app has to ask for none
    no_driver = work / "no-vulkan-driver.json"
    no_driver.write_text('{"file_format_version": "1.0.0"}', encoding="utf-8")
    os.environ["VK_DRIVER_FILES"] = str(no_driver)
    os.environ["VK_ICD_FILENAMES"] = str(no_driver)


@contextlib.contextmanager
def running(package: Package, work: Path, flags: list[str] | Callable[[], list[str]], run_mode: str = EDITOR_RUN_MODE) -> Iterator[tuple]:
    """(client, process) of the package's program with the control API, started where a double click starts it and checked to run in
    `run_mode`. `flags` as a function is asked again for each start, so that a port it chooses is a fresh one (`launch_app`). Quits it and
    reads its log when the block ends well: no line of a Warning or worse is allowed, and engine.log must lie in the user folder."""
    ports: list[int] = []
    log = work / "user" / "engine.log"

    def command() -> list[str]:
        ports.append(free_port())
        log.unlink(missing_ok=True)
        return [str(package.executable), "--control", f"--control-port={ports[-1]}", *(flags() if callable(flags) else flags)]

    def ready(process):
        client = process.connect(ports[-1])
        return client, client.call("status")  # answered by the main loop, so every server of the start is listening

    process, (client, status) = launch_app(command, ready, cwd=package.start_folder)
    try:
        if run_mode == EDITOR_RUN_MODE and status["runMode"] != run_mode:
            raise Skipped(f"this build has no editor: it runs in the {status['runMode']} mode")
        check(status["runMode"] == run_mode, f"the app runs in the {status['runMode']} mode, not in {run_mode}")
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


def check_release_and_migration(package: Package, work: Path) -> None:
    older = player_smoke.copy_sample(work / "older")
    originals = player_smoke.turn_back(older)
    with running(package, work, ["--headless", "--manual-clock", f"--project={older}"]) as (client, process):
        player_smoke.check_migrated(client, older, originals, in_editor=True)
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


def mcp_flags(ports: list[int], flags: list[str]) -> Callable[[], list[str]]:
    """The flags of `running` for a program with an MCP server: each start takes a fresh port and appends it to `ports`."""

    def fresh() -> list[str]:
        ports.append(free_port())
        return [*flags, "--mcp", f"--mcp-port={ports[-1]}"]

    return fresh


def check_mcp(package: Package, work: Path) -> None:
    ports: list[int] = []
    with running(package, work, mcp_flags(ports, ["--headless"])) as (_client, _process):
        port = ports[-1]
        token = (work / "editor" / "mcp-token").read_text(encoding="utf-8").strip()
        opened = mcp_call(port, token, {"jsonrpc": "2.0", "id": 1, "method": "initialize",
                                        "params": {"protocolVersion": MCP_PROTOCOL, "capabilities": {},
                                                   "clientInfo": {"name": "app_smoke", "version": "1"}}})
        check("serverInfo" in opened.get("result", {}), f"initialize answered {opened}")
        listed = mcp_call(port, token, {"jsonrpc": "2.0", "id": 2, "method": "tools/list"})
        check(bool(listed.get("result", {}).get("tools")), f"tools/list answered {listed}")


def check_without_project(package: Package, work: Path) -> None:
    before = package_files(package)
    with running(package, work, ["--headless", "--manual-clock"]) as (client, _process):
        client.call("step", {"frames": 2})
        player_smoke.check_new_app(client, work / "from-dialog")
        client.call("scene_set", {"node": "Message", "component": "UICanvasComponent", "path": "referenceWidth",
                                  "value": player_smoke.EDITED_WIDTH})
        saved = Path(client.call("scene_save")["file"])
        expected = work / "user" / "no-project" / package.version / player_smoke.SCENE_CONFIG
        check(saved.resolve() == expected.resolve(), f"scene_save wrote {saved}, not {expected}")
        check(f'referenceWidth="{player_smoke.EDITED_WIDTH}"' in expected.read_text(encoding="utf-8"), f"{expected} does not hold the edit")
    check_untouched(package, before, "a new game and a save without a project")


def check_window(package: Package, work: Path, picture: Path | None, flags: list[str], run_mode: str = EDITOR_RUN_MODE) -> None:
    before = package_files(package)
    with running(package, work, ["--hidden-window", "--manual-clock", *flags], run_mode) as (client, process):
        client.call("step", {"frames": 5})
        check(METAL_LINE in process.log_path.read_text(errors="replace"), f"the app's log has no line {METAL_LINE!r}")
        shot = client.call("screenshot", {"maxSize": SCREENSHOT_SIZE})
        png = base64.b64decode(shot["png_base64"])
        if picture:
            picture.write_bytes(png)
        colors = len(read_png(png).colors())
        check(colors >= MIN_SCREENSHOT_COLORS, f"the screenshot of the window has {colors} colours")
    check_untouched(package, before, "a run in a window")


def check_project_app(package: Package, work: Path, source: Path, source_before: dict[Path, bytes], switch_off: bool) -> None:
    before = package_files(package)
    with running(package, work, ["--headless", "--manual-clock"], PLAY_RUN_MODE) as (client, process):
        games = client.call("list_apps")
        check([game["name"] for game in games["apps"]] == [PROJECT_APP_NAME] and games.get("active") == PROJECT_APP_NAME,
              f"list_apps does not name the project: {games}")
        player_smoke.check_shown(client, PROJECT_APP_SCENE, "Back")
        player_smoke.click(client, "Back", "SampleMenu")
        player_smoke.check_shown(client, "Menu", "Play")
        logged = NO_SWITCH_LINE in process.log_path.read_text(errors="replace")
        check(logged == switch_off, f"the app's log {'has' if logged else 'has no'} line {NO_SWITCH_LINE!r}")
    check_untouched(package, before, "a play of the app")
    kept = [path for path in (work / "user" / "saves").rglob("*") if path.is_file()]
    check(bool(kept), f"the script's value is not under {work / 'user' / 'saves'}")
    check(files_under(source) == source_before, f"making and running the app changed the project {source}")


def export_job(client) -> Path:
    """Runs `export.start` as the Export window stands and answers the folder the job names."""
    started = client.call("editor_command", {"id": "export.start"})
    check("job" in started, f"export.start started no job: {started}")
    deadline = time.monotonic() + EXPORT_TIMEOUT_SECONDS
    job = client.call("job_status", {"id": started["job"], "wait": JOB_WAIT_SECONDS})
    while job["state"] == "running":
        check(time.monotonic() < deadline, f"the export did not end in {EXPORT_TIMEOUT_SECONDS} s")
        job = client.call("job_status", {"id": started["job"], "wait": JOB_WAIT_SECONDS})
    lines = "\n".join(line["text"] for line in job["lines"])
    check(job["state"] == "succeeded", f"the export ended {job['state']}: {job.get('error')}\n{lines}")
    return Path(job["result"]["folder"])


def fetch(address: str) -> tuple[bytes, str]:
    """The body and the content type of a `GET` of `address`, with no proxy of the system in between."""
    opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
    with opener.open(address, timeout=FETCH_TIMEOUT_SECONDS) as answer:
        return answer.read(), answer.headers.get("Content-Type", "")


def check_web_page(folder: Path, project: Path) -> None:
    """The folder of the web export: the pack holds the project's files as they are, the zip the page alone."""
    read = data_project.read_project(project)
    check(folder == project / "dist" / f"{read.name}-web-release", f"the export wrote into {folder}")
    index = json.loads((folder / "project.json").read_text(encoding="utf-8"))
    check(index["name"] == read.title, f"the pack names {index['name']!r}, not {read.title!r}")
    data = (folder / "project.data").read_bytes()
    packed, offset = {}, 0
    for entry in index["files"]:
        check(entry["path"].startswith(f"{web_project.PACK_ROOT}/"), f"{entry['path']} of the pack is outside the project's folder")
        packed[entry["path"].removeprefix(f"{web_project.PACK_ROOT}/")] = data[offset:offset + entry["size"]]
        offset += entry["size"]
    check(offset == len(data), f"project.data holds {len(data)} bytes, its index {offset}")
    for relative in (package_app.PROJECT_MANIFEST, player_smoke.SCENE_CONFIG, player_smoke.SCRIPT):
        check(packed.get(Path(relative).as_posix()) == (project / relative).read_bytes(), f"the pack does not hold {relative} as it is")
    outside = sorted(path for path in packed if path != package_app.PROJECT_MANIFEST and path.split("/")[0] not in ("config", "assets"))
    check(not outside, f"the pack holds more than the project's content: {outside}")
    with zipfile.ZipFile(folder / f"{read.name}-web.zip") as archive:
        names = set(archive.namelist())
    page = {web_packager.INDEX_NAME, f"{data_project.PLAYER_TARGET}.wasm", "project.data", "project.json", web_packager.MANIFEST_NAME}
    check(page <= names and package_desktop.MARKER_NAME not in names, f"the zip holds {sorted(names)}")


def check_served_page(client, folder: Path) -> None:
    """`export.run` serves the page of `folder` to this machine until `export.stop`."""
    client.call("step", {"frames": 2})
    client.call("editor_command", {"id": "export.run"})
    address = client.call("editor_panels", {"id": "ExportPanel", "bind": "export.serveUrl"})["value"]
    check(address.startswith("http://127.0.0.1:"), f"the panel gives no address of the server: {address!r}")
    for target, name, kind in (("", web_packager.INDEX_NAME, "text/html"), ("project.json", "project.json", "application/json"),
                               (f"{data_project.PLAYER_TARGET}.wasm", f"{data_project.PLAYER_TARGET}.wasm", "application/wasm")):
        body, served_as = fetch(address + target)
        check(body == (folder / name).read_bytes(), f"{address}{target} is not {name} of the folder")
        check(served_as.split(";")[0] == kind, f"{name} is served as {served_as!r}, not {kind}")
    client.call("editor_command", {"id": "export.stop"})
    client.call("step", {"frames": 2})
    try:
        fetch(address)
    except OSError:
        return
    check(False, f"{address} still answers after export.stop")


def project_files(project: Path) -> dict[str, bytes]:
    """The files of a project folder by their paths in it, without what its exports put into it."""
    files = {path.relative_to(project).as_posix(): data for path, data in files_under(project).items()}
    return {name: data for name, data in files.items() if not name.startswith("dist/")}


def check_apk(folder: Path, project: Path, keys: Path) -> None:
    """The folder of the APK export: signed with the key in `keys`, holding the made-up player and the project's files as they are."""
    read = data_project.read_project(project)
    check(folder == project / "dist" / f"{read.name}-android-release", f"the export wrote into {folder}")
    apk = folder / f"{read.name}.apk"
    marker = (folder / package_desktop.MARKER_NAME).read_text(encoding="utf-8")
    check(marker == f"{apk.name}\n", f"the marker of {folder} holds {marker!r}")

    certificate = keys / android_signing.CERTIFICATE_NAME
    key = rsa_key.read_private_key(keys / android_signing.KEY_NAME)
    check(key.n == rsa_key.read_certificate(certificate).n, f"{certificate} is not the certificate of the key beside it")
    try:
        apk_verifier.verify(apk, certificate)
    except AssertionError as error:
        raise SmokeFailure(f"the signature of {apk} does not verify") from error

    with zipfile.ZipFile(apk) as archive:
        check(archive.testzip() is None, f"{apk} has a damaged entry")
        entries = {name: archive.read(name) for name in archive.namelist()}
    for name, content in ANDROID_PARTS.items():
        if name.startswith("apk/"):
            check(entries.get(name.removeprefix("apk/")) == content, f"the APK does not hold the player's {name}")
    bundle = {name.removeprefix(BUNDLE): data for name, data in entries.items() if name.startswith(BUNDLE)}
    index = bundle.pop("bagi-files.txt", b"").decode("utf-8").splitlines()[1:]
    check(sorted(index) == sorted(bundle), f"bagi-files.txt names {sorted(index)}, the APK holds {sorted(bundle)}")
    content = {name: data for name, data in project_files(project).items()
               if name == package_app.PROJECT_MANIFEST or name.split("/")[0] in ("config", "assets")}
    packed = {name.removeprefix("content/app/"): data for name, data in bundle.items() if name.startswith("content/app/")}
    check(packed == content, f"content/app of the APK differs from the project in {sorted(packed.items() ^ content.items())[:5]}")
    for name, part in (("content/engine/config/Game.xml", "engine/config/Game.xml"),
                       ("content/platform/config/ApplicationConfig.xml", "engine/mobile/config/ApplicationConfig.xml"),
                       ("content/engine/config/shaders/Lit.shaderbin", "shaders/Lit.shaderbin")):
        check(bundle.get(name) == ANDROID_PARTS[part], f"{name} of the APK is not the player's {part}")

    root = android_manifest.read(entries["AndroidManifest.xml"]).root
    label = root.named("application")[0].attribute("label").value
    version = root.attribute("versionCode").value
    check((label, version) == (PROJECT_APP_NAME, 1), f"the manifest has the label {label!r} and the version code {version}")
    check(root.attribute("package", None).value != android_player.PLACEHOLDER_PACKAGE, "the manifest keeps the player's package name")


def export_in_editor(editor: Package, work: Path, project: Path) -> Path:
    """Exports `project` in the editor's package, as its app, its web page and its APK, and answers the folder of the app."""
    before = package_files(editor)
    with running(editor, work, ["--headless", "--manual-clock", f"--project={project}"]) as (client, process):
        client.call("step", {"frames": 2})
        check(NO_SWITCH_LINE not in process.log_path.read_text(errors="replace"), f"the editor's package logged {NO_SWITCH_LINE!r}")
        client.call("editor_command", {"id": "view.export"})
        app = export_job(client)
        client.call("editor_panel_set", {"id": "ExportPanel", "bind": "export.web", "value": True})
        client.call("editor_panel_set", {"id": "ExportPanel", "bind": "export.desktop", "value": False})
        page = export_job(client)
        check_web_page(page, project)
        check_served_page(client, page)
        kept = project_files(project)
        keys = work / "keys"
        check(not keys.exists(), f"an export of the app or the page made {keys}")
        client.call("editor_panel_set", {"id": "ExportPanel", "bind": "export.android", "value": True})
        client.call("editor_panel_set", {"id": "ExportPanel", "bind": "export.web", "value": False})
        check_apk(export_job(client), project, keys)
        check(project_files(project) == kept, f"the export of the APK changed the project {project}")
    check_untouched(editor, before, "the exports")
    return app


def check_editor_export(editor: Package, work: Path, source: Path, picture: Path | None) -> None:
    folder = export_in_editor(editor, work, source)
    name = data_project.read_project(source).name
    check(folder == source / "dist" / f"{name}-app", f"the export wrote into {folder}")
    check((folder / f"{name}-macos-{platform.machine()}.zip").is_file(), f"there is no zip of the app in {folder}")
    # After the export: the open of the older project migrated it, and the package lies in its dist folder
    source_before = files_under(source)
    app = bundle_of(folder / f"{name}.app")
    check_project_app(app, work, source, source_before, switch_off=True)
    check_window(app, work, picture, [], PLAY_RUN_MODE)


def check_chat_at_start(package: Package, work: Path) -> None:
    before = package_files(package)
    with running(package, work, ["--headless", "--manual-clock"]) as (client, process):
        client.call("step", {"frames": CHAT_STARTUP_FRAMES})
        log = process.log_path.read_text(errors="replace")
        for line in (CHAT_WORKSPACE_LINE, DESKTOP_LAYOUT_LINE):
            check(line in log, f"the app's log has no line {line!r}")
        check("MCP: listening" not in log, "the app started the MCP server by itself")
    check_untouched(package, before, "a start in the Chat workspace")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument("--exe", type=Path, help="a built BagiPlayer with the editor: the package is made from its build")
    source.add_argument("--app", type=Path, help="a package that exists: the app, or the BagiEngine folder of the Windows one")
    parser.add_argument("--flat", action="store_true", help="with --exe: make the layout of the Windows package, not the app")
    parser.add_argument("--chat", action="store_true", help="with --exe: make the app as `export.py --app --chat` does and check its start")
    parser.add_argument("--project-app", action="store_true", help="with --exe: make an app of a project folder and play it")
    parser.add_argument("--editor-export", action="store_true",
                        help="with --exe: make the editor's app, export a project folder in it and play the exported app")
    parser.add_argument("--picture", type=Path, help="the app only: where to keep the screenshot of the window")
    args = parser.parse_args(argv)
    if args.flat and args.app:
        parser.error("--flat goes with --exe: the layout of --app is seen in its folder")
    if args.chat and (args.app or args.flat):
        parser.error("--chat goes with --exe and makes the macOS app: the layout of --app is seen in its folder")
    if args.project_app and (args.app or args.flat or args.chat):
        parser.error("--project-app goes with --exe alone and makes the macOS app of a project")
    if args.editor_export and (args.app or args.flat or args.chat or args.project_app):
        parser.error("--editor-export goes with --exe alone: the editor's macOS app makes the app of a project")
    given = (args.app or args.exe).expanduser().resolve()
    if not given.exists():
        print(f"SKIPPED: there is no {given}")
        return EXIT_SKIPPED
    flat = args.flat or (args.app is not None and (given / package_desktop.MARKER_NAME).is_file())
    if not flat and sys.platform != "darwin":
        print("SKIPPED: a macOS app")
        return EXIT_SKIPPED
    if not flat and not has_window_session():
        print("SKIPPED: no window session")
        return EXIT_SKIPPED

    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as temp_dir:
        work = player_smoke.smoke_work_folder(temp_dir)
        answer = work / "latest.json"
        answer.write_text(json.dumps({"version": NEWER_VERSION, "url": RELEASE_LINK}), encoding="utf-8")
        try:
            picture = args.picture.resolve() if args.picture else None
            if args.project_app:
                source = make_source_project(work)
                source_before = files_under(source)
                package = make_project_app(given, source, work)
            elif args.editor_export:
                source = make_source_project(work)
                package = make_package(given, work, answer.as_uri(), flat=False, web_player=make_player_page(work),
                                       ready_player=make_android_player(work))
            else:
                package = copy_package(given, work, answer.as_uri()) if args.app else make_package(given, work, answer.as_uri(), flat, args.chat)
            friend_environment(work)
            steps: list[tuple[str, Callable[[], None]]]
            if args.project_app:
                steps = [("a project's app", lambda: check_project_app(package, work, source, source_before, switch_off=False)),
                         ("window", lambda: check_window(package, work, picture, [], PLAY_RUN_MODE))]
            elif args.editor_export:
                steps = [("export in the editor", lambda: check_editor_export(package, work, source, picture))]
            elif args.chat:  # the app of --chat opens the Chat workspace and connects nothing by itself: it has its own step only
                steps = [("chat at start", lambda: check_chat_at_start(package, work))]
            else:
                steps = [("older project and release", lambda: check_release_and_migration(package, work)),
                         ("MCP", lambda: check_mcp(package, work)),
                         ("without a project", lambda: check_without_project(package, work))]
                if package.bundle:  # the line it looks for is Metal's
                    project = player_smoke.copy_sample(work / "window")
                    steps.append(("window", lambda: check_window(package, work, picture, [f"--project={project}"])))
            for name, step in steps:
                print(f"{name}: running", flush=True)
                step()
        except Skipped as reason:
            print(f"SKIPPED: {reason}")
            return EXIT_SKIPPED
        except (SmokeFailure, AppLaunchError, package_desktop.PackageError, scenes.SceneError) as error:
            print(f"FAILED: {error}")
            return EXIT_FAILED
    print("PASSED")
    return EXIT_PASSED


if __name__ == "__main__":
    sys.exit(main())
