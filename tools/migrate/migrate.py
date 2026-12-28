#!/usr/bin/env python3
"""Rewrites the content files of an app (the scenes and node files of a `config/` folder) to the current content version, and the
headers of its scenario and replay files.

    python3 engine/tools/migrate/migrate.py [ROOT | --root DIR] [--check] [--diff] [--backup DIR] [--content-version N] [--exe PATH]

The migration is C++ (`src/Modules/BECore/Migrate/CLAUDE.md`). This command finds its program `BagiMigrate`, builds it when a
configured build folder has none or one of another content version, runs it and makes the `--diff`. `CLAUDE.md` has the contract.

The `.jsonl` headers are JSON and no document of the program's XML model, so a second pass here rewrites them: in the first line of a
scenario or a replay the key `game` becomes `app`, and no other byte changes.

Exit code: 0 all current or all written, 1 `--check` found a file that needs a change, 2 an error, the higher of the program's and
the pass's; 2 also when there is no program to run. Standard library only.
"""

from __future__ import annotations

import argparse
import codecs
import difflib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path
from typing import Iterator, List, Optional, Sequence, Tuple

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
EXIT_OK, EXIT_PENDING, EXIT_ERROR = 0, 1, 2
# A preset of the OS to name when nothing is configured
PRESETS = {"darwin": "macos-debug", "win32": "windows-msvc-debug"}
OTHER_PRESET = "linux-server-release"
STEPS_REFUSED = ("migrate: there is no --steps: an app's own step is C++, a source added to its BagiMigrate target with a static "
                 "MigrationStepRegistrar (engine/src/Modules/BECore/Migrate/CLAUDE.md)")
LINES_EXTENSION = ".jsonl"
BACKUP_MARKER = ".bagi-migration-backup"  # `kMigrationBackupMarker`
HEADER_MARKS = ("scenario", "replay")  # a header has one of them, its integer format version
OLD_KEY, NEW_KEY = "game", "app"
JSON_TOKEN = re.compile(r'"(?:[^"\\]|\\.)*"|[\[\]{}]')  # the strings and brackets of a text that parsed
KEY_COLON = re.compile(r"\s*:")
# The folders the program leaves out (`MigrationRun.cpp`), so that the two passes see one tree
SKIPPED_FOLDERS = (".git", "node_modules", ".venv", "external", "__pycache__", ".bagi-backup")
SKIPPED_PREFIX = "build"
CONTENT_FOLDER = "config"  # searched whole, but for what a run or a tool writes beside the content of a root that is one
SKIPPED_AT_CONTENT_ROOT = (".git", ".bagi-backup")
ENGINE_MARKS = (".git", "tools/migrate/migrate.py")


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
    """The folders whose `build/` may hold the program. The app that carries this engine comes first: its own steps are compiled
    into its program only."""
    app = engine_root.parent
    if engine_root.name == ENGINE_SUBMODULE and (app / "CMakeLists.txt").is_file():
        return [app, engine_root]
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


class HeaderError(Exception):
    """A header that cannot be rewritten."""

    def __init__(self, line: int, message: str) -> None:
        super().__init__(message)
        self.line = line


def _is_skipped(parent: Path, root: Path, name: str, in_config: bool) -> bool:
    if in_config:
        return parent == root and (name in SKIPPED_AT_CONTENT_ROOT or name.startswith(SKIPPED_PREFIX))
    if name in SKIPPED_FOLDERS or name.startswith(SKIPPED_PREFIX):
        return True
    return parent == root and name == ENGINE_SUBMODULE and any((parent / name / mark).exists() for mark in ENGINE_MARKS)


def _is_marked_backup(folder: Path, in_config: bool) -> bool:
    """Whether an earlier run keeps originals in `folder`. Below `config` the engine loads everything, marked or not."""
    return not (in_config or folder.name == CONTENT_FOLDER) and (folder / BACKUP_MARKER).exists()


def _backup_refused(root: Path, backup: Path) -> bool:
    """Whether the program refused `backup` (`BackupToMark` of `MigrationRun.cpp`): a folder below the root that its scan would
    search is refused when it lies in `config`, and one it takes has the marker before the first file is written."""
    if root not in backup.parents:
        return False
    parent, in_config = root, root.name == CONTENT_FOLDER
    for name in backup.relative_to(root).parts:
        if _is_skipped(parent, root, name, in_config):
            return False
        in_config = in_config or name == CONTENT_FOLDER
        parent /= name
    return in_config or not (backup / BACKUP_MARKER).exists()


def _lines_files(root: Path, backup: Optional[Path]) -> Iterator[Path]:
    """The `.jsonl` files below `root`; a linked folder is not entered and a linked file is not yielded, since writing it would put a file in the
    link's place. The copies in `backup` and in a marked folder of an earlier run are nobody's to rewrite."""
    for current, folders, files in os.walk(root):
        parent = Path(current)
        in_config = CONTENT_FOLDER in (root.name, *parent.relative_to(root).parts)
        folders[:] = sorted(name for name in folders if parent / name != backup and not _is_skipped(parent, root, name, in_config)
                            and not _is_marked_backup(parent / name, in_config))
        for name in sorted(files):
            if name.endswith(LINES_EXTENSION) and (parent / name).is_file() and not (parent / name).is_symlink():
                yield parent / name


def _renamed_header(number: int, line: str) -> Optional[str]:
    """`line` with its key `game` renamed; None when it is not the header of a scenario or a replay."""
    try:
        header = json.loads(line)
    except (ValueError, RecursionError):
        return None
    if not isinstance(header, dict) or not any(type(header.get(mark)) is int for mark in HEADER_MARKS):
        return None
    if OLD_KEY not in header:
        return line
    if NEW_KEY in header:
        raise HeaderError(number, f'the header has both "{OLD_KEY}" and "{NEW_KEY}"')
    # Only the token of the key is replaced: writing the object again would change the spacing and the numbers
    pieces, copied, depth = [], 0, 0
    for token in JSON_TOKEN.finditer(line):
        text = token.group()
        if text in ("{", "["):
            depth += 1
        elif text in ("}", "]"):
            depth -= 1
        elif depth == 1 and KEY_COLON.match(line, token.end()) and json.loads(text) == OLD_KEY:
            pieces += [line[copied:token.start()], json.dumps(NEW_KEY)]
            copied = token.end()
    return "".join(pieces) + line[copied:]


def migrated_lines(data: bytes) -> Optional[bytes]:
    """The bytes of a scenario or replay file as the engine reads it now (`data` itself when it already does), else None."""
    start = len(codecs.BOM_UTF8) if data.startswith(codecs.BOM_UTF8) else 0
    for number, line in enumerate(data[start:].splitlines(keepends=True), start=1):
        if line.strip():
            try:
                renamed = _renamed_header(number, line.decode("utf-8"))
            except UnicodeDecodeError:
                return None
            return None if renamed is None else data[:start] + renamed.encode("utf-8") + data[start + len(line):]
        start += len(line)
    return None


def _write_synced(stream, data: bytes) -> None:
    stream.write(data)
    stream.flush()
    os.fsync(stream.fileno())


def _back_up(source: Path, data: bytes, first: Path) -> None:
    """Copies to `first`, else to the next free `<name>.<n>`: nothing is written over, and a copy that has these bytes is enough."""
    first.parent.mkdir(parents=True, exist_ok=True)
    candidate, number = first, 2
    while os.path.lexists(candidate):
        # A link, or the file itself under another name, is no copy of it
        if not candidate.is_symlink() and not os.path.samefile(candidate, source) and candidate.read_bytes() == data:
            return
        candidate, number = Path(f"{first}.{number}"), number + 1
    copy = open(candidate, "xb")
    try:
        with copy:
            _write_synced(copy, data)
    except OSError:
        candidate.unlink(missing_ok=True)
        raise


def _replace(path: Path, data: bytes) -> None:
    handle, temporary = tempfile.mkstemp(prefix=f"{path.name}.", suffix=".tmp", dir=path.parent)
    try:
        with os.fdopen(handle, "wb") as stream:
            _write_synced(stream, data)
        shutil.copymode(path, temporary)
        os.replace(temporary, path)
    finally:
        Path(temporary).unlink(missing_ok=True)


def migrate_headers(root: Path, check: bool, diff: bool, backup: Optional[Path]) -> int:
    """The pass over the `.jsonl` files below `root`, with the program's options and exit codes. Silent when none is a scenario or
    a replay."""
    out = sys.stdout.buffer
    writes = not (check or diff)
    changes: List[Tuple[str, bytes, bytes]] = []
    current = failed = 0
    for path in _lines_files(root, backup):
        rel = path.relative_to(root).as_posix()
        try:
            data = path.read_bytes()
            after = migrated_lines(data)
            if after is None:
                continue
            if after == data:
                current += 1
                continue
            if writes:
                if backup:
                    _back_up(path, data, backup / rel)
                _replace(path, after)
        except HeaderError as error:
            print(f"{rel}:{error.line}: {error}", file=sys.stderr)
            failed += 1
            continue
        except OSError as error:
            print(f"{rel}: not changed: {error}", file=sys.stderr)
            failed += 1
            continue
        changes.append((rel, data, after))
        renamed = f'header "{OLD_KEY}" to "{NEW_KEY}"'
        out.write(f"{rel}: {f'needs migration ({renamed})' if check else renamed}\n".encode("utf-8"))
    if diff:
        for change in changes:
            _write_diff(out, *change)
    found = len(changes) + current + failed
    if found:
        verb = "need migration" if check else "would change" if diff else "changed"
        noun = "scenario or replay file" if found == 1 else "scenario and replay files"
        out.write(f"migrate: {found} {noun}: {len(changes)} {verb}, {current} current, {failed} failed\n".encode("utf-8"))
    out.flush()
    if failed:
        return EXIT_ERROR
    return EXIT_PENDING if check and changes else EXIT_OK


def main(argv: Optional[Sequence[str]] = None, engine_root: Path = ENGINE_ROOT) -> int:
    parser = argparse.ArgumentParser(description="Rewrite the content, scenario and replay files of an app to what the engine reads now.")
    parser.add_argument("folder", nargs="?", help="the app folder (same as --root)")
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

    backup = Path(args.backup).resolve() if args.backup else None
    command = [str(program), str(root)]
    if args.check:
        command.append("--check")
    if backup:
        command += ["--backup", str(backup)]
    if args.content_version is not None:
        command += ["--content-version", str(args.content_version)]
    sys.stdout.flush()
    code = _run_with_diff(command, root) if args.diff else _exit_code(subprocess.run(command).returncode)
    # For another content version the program writes nothing, and the run as a whole does not
    if args.content_version is not None and args.content_version != content_version(engine_root):
        return code
    # A backup folder the program did not take gets no originals of this pass either
    if backup and not (args.check or args.diff) and _backup_refused(root, backup):
        return code
    return max(code, migrate_headers(root, args.check, args.diff, backup))


if __name__ == "__main__":
    sys.exit(main())
