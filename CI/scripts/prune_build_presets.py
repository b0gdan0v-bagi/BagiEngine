#!/usr/bin/env python3
"""Removes the CMake build folders a worker made for one entry and keeps its default preset.

    python3 CI/scripts/prune_build_presets.py [--root <R>] [--keep <preset>]... [--dry-run]

`<R>/build/<name>` is a build folder when it is a real directory (never a symlink) holding `CMakeCache.txt`; a folder without
it (`build/web-venv`, a scratch folder) is never touched. The default preset of the OS stays (macOS `macos-debug`, Windows
`windows-msvc-debug` and `windows-clang-debug`, Linux `linux-server-release`); `--keep` replaces that list. A folder Ninja is
using (a `.ninja_lock` file, or a `.ninja_log` written in the last `BUSY_SECONDS`) is left alone, so a build or a test run of
another session is never cut under its feet. Each folder prints `removed|would remove|kept|busy|failed <name> <size>` and the
last line the total freed. Works for a game's root and for `<game>/engine` alike. A root with no `build/` has nothing to do.
Exit 0 done, 1 a folder could not be removed, 2 a bad argument. Standard library only.
"""

from __future__ import annotations

import argparse
import os
import re
import shutil
import sys
import time
from pathlib import Path
from typing import List, Optional, Sequence

EXIT_OK, EXIT_FAILED, EXIT_ERROR = 0, 1, 2

BUSY_SECONDS = 120
PLAIN_NAME = re.compile(r"[A-Za-z0-9._-]+")
DEFAULT_KEEP = {
    "darwin": ("macos-debug",),
    "win32": ("windows-msvc-debug", "windows-clang-debug"),
    "linux": ("linux-server-release",),
}


def default_keep() -> List[str]:
    return list(DEFAULT_KEEP.get(sys.platform, ()))


def is_build_folder(entry: Path) -> bool:
    return not entry.is_symlink() and entry.is_dir() and (entry / "CMakeCache.txt").is_file()


def is_busy(folder: Path, now: float) -> bool:
    if (folder / ".ninja_lock").exists():
        return True
    try:
        return now - (folder / ".ninja_log").stat().st_mtime < BUSY_SECONDS
    except OSError:
        return False


def folder_size(folder: Path) -> int:
    total = 0
    for path, _, files in os.walk(folder, followlinks=False):
        for name in files:
            try:
                total += os.lstat(os.path.join(path, name)).st_size
            except OSError:
                pass  # removed by a running build while we count
    return total


def human(size: int) -> str:
    value = float(size)
    for unit in ("B", "KB", "MB", "GB"):
        if value < 1024:
            return f"{value:.1f} {unit}"
        value /= 1024
    return f"{value:.1f} TB"


def prune(root: Path, keep: Sequence[str], dry_run: bool, now: float) -> int:
    build = root / "build"
    if not build.is_dir():
        print(f"prune_build_presets: no build folder in {root}, nothing to do")
        return EXIT_OK
    freed = 0
    failed = False
    for entry in sorted(build.iterdir()):
        if not is_build_folder(entry):
            continue
        size = folder_size(entry)
        if entry.name in keep:
            print(f"kept {entry.name} {human(size)}")
        elif is_busy(entry, now):
            print(f"busy {entry.name} {human(size)}")
        elif dry_run:
            print(f"would remove {entry.name} {human(size)}")
            freed += size
        else:
            try:
                shutil.rmtree(entry)
            except OSError as error:
                print(f"failed {entry.name} {human(size)}: {error}", file=sys.stderr)
                failed = True
                continue
            print(f"removed {entry.name} {human(size)}")
            freed += size
    print(f"{'would free' if dry_run else 'freed'} {human(freed)}")
    return EXIT_FAILED if failed else EXIT_OK


def main(argv: Optional[List[str]] = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--root", type=Path, default=Path("."), help="the repository (a game's root or <game>/engine)")
    parser.add_argument("--keep", action="append", help="a preset to keep, repeatable (default: the default preset of this OS)")
    parser.add_argument("--dry-run", action="store_true", help="print what would be removed, remove nothing")
    args = parser.parse_args(argv)

    keep = args.keep if args.keep else default_keep()
    for name in keep:
        if not PLAIN_NAME.fullmatch(name) or name in (".", ".."):
            print(f"prune_build_presets: not a plain preset name: {name!r}", file=sys.stderr)
            return EXIT_ERROR
    if not args.root.is_dir():
        print(f"prune_build_presets: not a folder: {args.root}", file=sys.stderr)
        return EXIT_ERROR
    return prune(args.root, keep, args.dry_run, time.time())


if __name__ == "__main__":
    sys.exit(main())
