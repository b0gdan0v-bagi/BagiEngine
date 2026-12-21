#!/usr/bin/env python3
"""Rewrites the content files of a game (the scenes and node files of a `config/` folder) to the current content version.

    python3 engine/tools/migrate/migrate.py [ROOT | --root DIR] [--check] [--diff] [--backup DIR] [--content-version N] [--exe PATH]

The migration is C++ (`src/Modules/BECore/Migrate/CLAUDE.md`). This command finds its program `BagiMigrate`, builds it when a
configured build folder has none or one of another content version, runs it and makes the `--diff`. `CLAUDE.md` has the contract.

Exit code: the program's (0 all current or all written, 1 `--check` found a file that needs a step, 2 an error); 2 also when there is
no program to run. Standard library only.
"""

from __future__ import annotations

import argparse
import difflib
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path
from typing import List, Optional, Sequence, Tuple

ENGINE_ROOT = Path(__file__).resolve().parents[2]
CONTENT_VERSION_HEADER = Path("src/Modules/BECore/Config/ContentVersion.h")
CONTENT_VERSION = re.compile(r"\bkContentVersion\s*=\s*(\d+)\s*;")
TARGET = "BagiMigrate"
EXECUTABLE = TARGET + (".exe" if os.name == "nt" else "")
EXECUTABLE_VARIABLE = "BAGI_MIGRATE"
ENGINE_SUBMODULE = "engine"  # the folder a game carries this repository as
CROSS_TOOLCHAINS = ("emscripten", "android")  # their build folders have no BagiMigrate target
PROBE_TIMEOUT_SECONDS = 60
BUILD_LOG_LINES = 40
EXIT_OK, EXIT_ERROR = 0, 2
# A preset of the OS to name when nothing is configured
PRESETS = {"darwin": "macos-debug", "win32": "windows-msvc-debug"}
OTHER_PRESET = "linux-server-release"
STEPS_REFUSED = ("migrate: there is no --steps: a game's own step is C++, a source added to its BagiMigrate target with a static "
                 "MigrationStepRegistrar (engine/src/Modules/BECore/Migrate/CLAUDE.md)")


class ProgramError(Exception):
    """There is no program to run; the message says why and what to do."""


def content_version(engine_root: Path) -> int:
    header = engine_root / CONTENT_VERSION_HEADER
    try:
        match = CONTENT_VERSION.search(header.read_text(encoding="utf-8"))
    except OSError as error:
        raise ProgramError(f"cannot read {header}: {error.strerror or error}") from None
    if not match:
        raise ProgramError(f"{header} has no `kContentVersion = <number>;`")
    return int(match.group(1))


def search_roots(engine_root: Path) -> List[Path]:
    """The folders whose `build/` may hold the program. The game that carries this engine comes first: its own steps are compiled
    into its program only."""
    game = engine_root.parent
    if engine_root.name == ENGINE_SUBMODULE and (game / "CMakeLists.txt").is_file():
        return [game, engine_root]
    return [engine_root]


def _is_native_build(folder: Path) -> bool:
    try:
        cache = (folder / "CMakeCache.txt").read_text(encoding="utf-8", errors="replace")
    except OSError:
        return False
    toolchain = re.search(r"^CMAKE_TOOLCHAIN_FILE:\w+=(.*)$", cache, re.MULTILINE)
    name = Path(toolchain.group(1)).name.lower() if toolchain else ""
    return not any(cross in name for cross in CROSS_TOOLCHAINS)


def find_program(engine_root: Path = ENGINE_ROOT) -> Tuple[Optional[Path], Optional[Path]]:
    """(the newest built program, the build folder to build it in). The first root that has a program or a configured native build
    folder decides; (None, None) when neither has."""
    for root in search_roots(engine_root):
        programs = list((root / "build").glob(f"*/bin/{EXECUTABLE}"))
        if programs:
            program = max(programs, key=lambda path: path.stat().st_mtime)
            return program, program.parent.parent
        folders = [folder for folder in (root / "build").glob("*") if _is_native_build(folder)]
        if folders:
            return None, max(folders, key=lambda folder: (folder / "CMakeCache.txt").stat().st_mtime)
    return None, None


def _is_current(program: Path, version: int) -> bool:
    try:
        done = subprocess.run([str(program), "--print-content-version"], capture_output=True, text=True, errors="replace",
                              timeout=PROBE_TIMEOUT_SECONDS)
    except (OSError, subprocess.SubprocessError):
        return False
    return done.returncode == 0 and done.stdout.strip() == str(version)


def _build(folder: Path) -> None:
    command = ["cmake", "--build", str(folder), "--target", TARGET]
    shown = subprocess.list2cmdline(command)
    # stderr: the caller reads stdout as the report
    print(f"migrate: building {TARGET} in {folder}", file=sys.stderr, flush=True)
    try:
        done = subprocess.run(command, capture_output=True, text=True, encoding="utf-8", errors="replace")
    except OSError as error:
        raise ProgramError(f"cmake cannot be run ({error.strerror or error}); build the program with: {shown}") from None
    if done.returncode != 0:
        log = "\n".join((done.stdout + done.stderr).splitlines()[-BUILD_LOG_LINES:])
        raise ProgramError(f"the build failed: {shown}\n{log}")


def ready_program(engine_root: Path, named: Optional[str]) -> Path:
    """The program that migrates to the content version of this checkout. A `named` one is taken as it is, never built."""
    version = content_version(engine_root)
    if named:
        program = Path(named).resolve()
        if not program.is_file():
            raise ProgramError(f"there is no program {program}")
        if not _is_current(program, version):
            raise ProgramError(f"{program} does not migrate to content version {version}: build {TARGET} of this checkout")
        return program

    program, folder = find_program(engine_root)
    if program and _is_current(program, version):
        return program
    if folder is None:
        root = search_roots(engine_root)[0]
        preset = PRESETS.get(sys.platform, OTHER_PRESET)
        raise ProgramError(f"no {TARGET} and no configured build folder below {root / 'build'}. Build it, in {root}:\n"
                           f"  cmake --preset {preset}\n  cmake --build --preset {preset} --target {TARGET}")
    _build(folder)
    program = folder / "bin" / EXECUTABLE
    if not program.is_file() or not _is_current(program, version):
        raise ProgramError(f"the build of {folder} gave no {TARGET} of content version {version}")
    return program


def _exit_code(returncode: int) -> int:
    if returncode >= 0:
        return returncode
    print(f"migrate: {TARGET} ended by signal {-returncode}", file=sys.stderr)
    return EXIT_ERROR


def _write_diff(out, rel: str, before: Optional[bytes], after: bytes) -> None:
    """`before` None: a file the root does not have, which a step that renames one writes."""
    lines = difflib.unified_diff((before or b"").decode("utf-8", errors="replace").splitlines(keepends=True),
                                 after.decode("utf-8", errors="replace").splitlines(keepends=True),
                                 fromfile="/dev/null" if before is None else f"a/{rel}", tofile=f"b/{rel}")
    for line in lines:
        out.write((line if line.endswith("\n") else line + "\n\\ No newline at end of file\n").encode("utf-8"))


def _run_with_diff(command: List[str], root: Path) -> int:
    """The program writes the new texts into a folder of their own; the diffs go between its report and its summary line."""
    with tempfile.TemporaryDirectory(prefix="bagi-migrate-") as folder:
        done = subprocess.run([*command, "--out", folder], stdout=subprocess.PIPE)
        lines = done.stdout.splitlines(keepends=True)
        summary = lines.pop() if lines and lines[-1].startswith(b"migrate:") else b""
        out = sys.stdout.buffer  # bytes, as the program printed them
        out.write(b"".join(lines))
        for after in sorted(path for path in Path(folder).rglob("*") if path.is_file()):
            rel = after.relative_to(folder).as_posix()
            source = root / rel
            _write_diff(out, rel, source.read_bytes() if source.exists() else None, after.read_bytes())
        out.write(summary)
        out.flush()
    return _exit_code(done.returncode)


def main(argv: Optional[Sequence[str]] = None, engine_root: Path = ENGINE_ROOT) -> int:
    parser = argparse.ArgumentParser(description="Rewrite the content files of a game to the current content version.")
    parser.add_argument("folder", nargs="?", help="the game folder (same as --root)")
    parser.add_argument("--root", help="the folder to search for content files (default: the current folder)")
    parser.add_argument("--check", action="store_true", help="write nothing; exit 1 when a file needs a step")
    parser.add_argument("--diff", action="store_true", help="print a unified diff of what would change and write nothing")
    parser.add_argument("--backup", metavar="DIR", help="copy the original of every file to DIR/<its path below the root> before it is rewritten")
    parser.add_argument("--content-version", type=int, metavar="N", help="do nothing and fail unless the steps end at content version N")
    parser.add_argument("--exe", metavar="PATH", help=f"the {TARGET} to run (default: ${EXECUTABLE_VARIABLE}, else the newest of the build folders)")
    parser.add_argument("--steps", action="append", help=argparse.SUPPRESS)
    args = parser.parse_args(argv)
    if args.steps:
        print(STEPS_REFUSED, file=sys.stderr)
        return EXIT_ERROR
    if args.folder and args.root and Path(args.folder).resolve() != Path(args.root).resolve():
        parser.error("the folder and --root differ")
    root = Path(args.root or args.folder or ".").resolve()
    try:
        program = ready_program(engine_root, args.exe or os.environ.get(EXECUTABLE_VARIABLE))
    except ProgramError as error:
        print(f"migrate: {error}", file=sys.stderr)
        return EXIT_ERROR

    command = [str(program), str(root)]
    if args.check:
        command.append("--check")
    if args.backup:
        command += ["--backup", str(Path(args.backup).resolve())]
    if args.content_version is not None:
        command += ["--content-version", str(args.content_version)]
    sys.stdout.flush()
    if args.diff:
        return _run_with_diff(command, root)
    return _exit_code(subprocess.run(command).returncode)


if __name__ == "__main__":
    sys.exit(main())
