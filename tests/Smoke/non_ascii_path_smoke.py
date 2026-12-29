#!/usr/bin/env python3
"""Smoke test of non-ASCII paths on the command line of a real program: a headless BagiStress.

    python tests/Smoke/non_ascii_path_smoke.py --exe build/windows-clang-debug/bin/BagiStress.exe [--migrate build/windows-clang-debug/bin/BagiMigrate.exe]

The arguments of the program, its own path included, must reach the engine as UTF-8: a project folder, a content overlay and a model file with
letters outside ASCII are opened, an editor started from such a folder restarts itself, and BagiMigrate (with --migrate) migrates such a
project. The letters are of two alphabets, so that no single
ANSI code page holds them all. Exit code: 0 passed, 1 failed, 77 skipped (no executable).
"""

import argparse
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ENGINE_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ENGINE_ROOT / "tools" / "control"))
sys.path.insert(0, str(ENGINE_ROOT / "tools" / "control" / "tests"))

from app_process import AppLaunchError, AppProcess, build_app_command, free_port, log_tail  # noqa: E402
from bagi_control_client import BagiControlClient, ConnectionClosed, ControlError, HandshakeError  # noqa: E402
from smoke import EXIT_FAILED, EXIT_PASSED, EXIT_SKIPPED, SmokeFailure, check  # noqa: E402

NON_ASCII = "\u043f\u0440\u043e\u0435\u043a\u0442-\u00fc"
MODEL = ENGINE_ROOT / "tools" / "stress" / "assets" / "models" / "physics_gem.glb"
STARTUP_TIMEOUT = 60.0  # generous: ctest runs several tests at a time
EXIT_TIMEOUT = 60.0
CLEANUP_TIMEOUT = 30.0  # for the restarted program of a failed case: one that never came up must not use up the time limit of ctest
IDLE_EXIT_SECONDS = 60  # the restarted program is no child of this test: one it lost track of ends by itself
POLL_SECONDS = 0.1
NOT_RESTARTED = "Editor: not restarted"
ERRORS = (SmokeFailure, AppLaunchError, ControlError, ConnectionClosed, HandshakeError, OSError, subprocess.TimeoutExpired)


def make_project(folder: Path) -> Path:
    (folder / "config").mkdir(parents=True)
    (folder / "project.xml").write_text('<project name="Smoke" startScene="Main"/>\n', encoding="utf-8")
    scene = '<SceneManager><scenes><scene type="Scene" name="Main"/></scenes></SceneManager>\n'
    (folder / "config" / "SceneConfig.xml").write_text(scene, encoding="utf-8")
    return folder


def check_scene_below(client: BagiControlClient, folder: Path) -> None:
    documents = client.call("editor_state")["documents"]
    files = [document["file"] for document in documents if document["kind"] == "scene"]
    expected = os.path.normcase(os.path.abspath(folder))
    below = [file for file in files if os.path.normcase(os.path.abspath(file)).startswith(expected + os.sep)]
    check(bool(below), f"the scene is not written below {folder}: {files}")


def check_editor_opens(exe: Path, flag: str, folder: Path) -> None:
    port = free_port()
    command = build_app_command(exe, port, manual_clock=False, extra=["--editor", f"{flag}={folder}"])
    with AppProcess(command, cwd=exe.parent) as process:
        with process.connect(port, STARTUP_TIMEOUT) as client:
            check_scene_below(client, folder)
            client.call("quit")
        check(process.stop(EXIT_TIMEOUT) == 0, process.exit_report() + f"\n{process.log_tail()}")


def listens(port: int) -> bool:
    with socket.socket() as probe:
        return probe.connect_ex(("127.0.0.1", port)) == 0


def connect_to_restarted(port: int, timeout: float = STARTUP_TIMEOUT) -> BagiControlClient:
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        client = BagiControlClient(port=port, timeout=timeout)
        try:
            client.connect()
            return client
        except (ConnectionError, ConnectionClosed):
            time.sleep(POLL_SECONDS)
    raise SmokeFailure(f"the restarted program does not answer on port {port}")


def quit_and_wait(port: int, startup_timeout: float = STARTUP_TIMEOUT, exit_timeout: float = EXIT_TIMEOUT) -> None:
    with connect_to_restarted(port, startup_timeout) as client:
        client.call("quit")
    deadline = time.monotonic() + exit_timeout
    while listens(port):
        check(time.monotonic() < deadline, "the restarted program still listens after quit")
        time.sleep(POLL_SECONDS)


def check_restart(exe: Path, project: Path) -> None:
    port = free_port()
    command = build_app_command(exe, port, manual_clock=False, extra=["--editor", f"--project={project}", f"--idle-exit={IDLE_EXIT_SECONDS}"])
    may_run = False  # whether a second program, which `with` does not stop, may be running
    try:
        with AppProcess(command, cwd=exe.parent) as process:
            with process.connect(port, STARTUP_TIMEOUT) as client:
                check_scene_below(client, project)
                may_run = True  # from the request on: the program may be started even when the answer is lost
                client.call("editor_command", {"id": "file.restart"})
            deadline = time.monotonic() + EXIT_TIMEOUT
            while process.exit_code is None:
                refused = NOT_RESTARTED in log_tail(process.log_path)
                may_run = not refused
                check(not refused and time.monotonic() < deadline, f"the program did not restart\n{process.log_tail()}")
                time.sleep(POLL_SECONDS)
            check(process.exit_code == 0, f"the program exited with code {process.exit_code}\n{process.log_tail()}")
        with connect_to_restarted(port) as client:
            check_scene_below(client, project)
        quit_and_wait(port)
        may_run = False
    finally:
        if may_run:
            try:
                quit_and_wait(port, CLEANUP_TIMEOUT, CLEANUP_TIMEOUT)
            except ERRORS as error:
                print(f"no restarted program was quit, one that runs ends at its idle limit: {error}")


def copy_program(exe: Path, folder: Path) -> Path:
    folder.mkdir()
    for library in exe.parent.glob("*.dll"):
        shutil.copy2(library, folder)
    return Path(shutil.copy2(exe, folder))


def check_model(exe: Path, folder: Path) -> None:
    folder.mkdir()
    model = Path(shutil.copy2(MODEL, folder))
    done = subprocess.run([str(exe), f"--check-model={model}"], cwd=exe.parent, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=EXIT_TIMEOUT, check=False)
    check(done.returncode == 0, f"--check-model exited with code {done.returncode}: {done.stdout.decode('utf-8', errors='replace')}")


def check_migration(migrate: Path, folder: Path) -> None:
    project = make_project(folder / "migrated")
    backup = folder / "backup"
    for arguments in ([str(project), "--backup", str(backup)], ["--root", str(project), "--check"]):
        done = subprocess.run([str(migrate), *arguments], cwd=migrate.parent, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=EXIT_TIMEOUT, check=False)
        check(done.returncode == 0, f"BagiMigrate {arguments} exited with code {done.returncode}: {done.stdout.decode('utf-8', errors='replace')}")
    check(backup.is_dir(), f"no backup was written into {backup}")


def run(exe: Path, migrate: Path | None, temp: Path) -> bool:
    editor_folder = temp / "editor"  # read through the environment, so ASCII
    editor_folder.mkdir()
    os.environ["BAGI_EDITOR_DIR"] = str(editor_folder)  # nothing of the person's is read or written

    project = make_project(temp / f"{NON_ASCII}-project")
    ascii_project = make_project(temp / "ascii-project")
    overlay = temp / f"{NON_ASCII}-overlay"
    overlay.mkdir()
    program = copy_program(exe, temp / f"{NON_ASCII}-program")

    cases = [
        ("project", lambda: check_editor_opens(exe, "--project", project)),
        # An ASCII project tells the program's own path apart from the project's
        ("restart from a non-ASCII folder", lambda: check_restart(program, ascii_project)),
        ("restart with a non-ASCII project", lambda: check_restart(program, project)),
        ("content overlay", lambda: check_editor_opens(exe, "--content-overlay", overlay)),
        ("model check", lambda: check_model(exe, temp / f"{NON_ASCII}-model")),
    ]
    if migrate is not None:
        cases.append(("content migration", lambda: check_migration(migrate, temp / f"{NON_ASCII}-migration")))
    passed = True
    for name, case in cases:
        try:
            case()
            print(f"non-ASCII path: {name}: passed", flush=True)
        except ERRORS as error:
            passed = False
            print(f"non-ASCII path: {name}: FAILED: {error}", flush=True)
    return passed


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--exe", type=Path, required=True, help="the built BagiStress")
    parser.add_argument("--migrate", type=Path, help="the built BagiMigrate")
    arguments = parser.parse_args()
    # A console or a pipe of an ANSI code page cannot print the names
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    exe = arguments.exe.resolve()
    if not exe.is_file():
        print(f"non-ASCII path: SKIPPED, there is no executable at {exe}")
        return EXIT_SKIPPED
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as folder:
        migrate = arguments.migrate.resolve() if arguments.migrate else None
        passed = run(exe, migrate, Path(folder).resolve())
    return EXIT_PASSED if passed else EXIT_FAILED


if __name__ == "__main__":
    sys.exit(main())
