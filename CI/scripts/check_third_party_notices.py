#!/usr/bin/env python3
"""Holds THIRD_PARTY_NOTICES.md to the tree of the engine.

Every folder of external/ (but the old emsdk submodule's, which a checkout keeps until its owner deletes it), every module of src/Modules/ without a CLAUDE.md of its own (the engine's own modules have one), every font
of assets/fonts/ and every source file under src/ that calls itself vendored in its first lines must have a row of the notices; every
row's path and licence file must exist, unless it lies in a submodule that is not checked out (an empty folder).

The copies of the Emscripten SDK's licence texts in web/licenses/ are held to the SDK the engine pins: a row that names one says
`emsdk <setup_emsdk.EMSDK_VERSION>` in its version, and where that SDK is installed on the machine (setup_emsdk.sdk_dir()), each copy of
a whole file reads equal to its source. Exit 0 when all hold, 1 with one line per problem.

    python3 CI/scripts/check_third_party_notices.py [--root <engine folder>]
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from setup_emsdk import EMSDK_VERSION, OLD_SUBMODULE, VERSION_FILE, read_installed_version, sdk_dir  # noqa: E402

NOTICES = "THIRD_PARTY_NOTICES.md"
FONT_SUFFIXES = {".ttf", ".otf", ".woff", ".woff2"}
SOURCE_SUFFIXES = {".h", ".hpp", ".c", ".cpp", ".inl"}
# A vendored file says so in its first lines ("Vendored: do not edit by hand.")
VENDORED_MARK = re.compile(r"\bVendored\b")
VENDORED_HEAD_LINES = 5
# A table row: the first cell is a path in backticks; the licence file is the fifth cell, a path in backticks (a note may follow it)
ROW = re.compile(r"^\|\s*`([^`]+)`\s*\|")
CELL_PATH = re.compile(r"`([^`]+)`")
VERSION_CELL = 2
LICENCE_CELL = 4
# A committed copy of a licence text of the Emscripten SDK -> the file of the installed SDK it copies whole (None: an excerpt)
SDK_LICENCE_COPIES = {
    "web/licenses/Emscripten-LICENSE.txt": "LICENSE",
    "web/licenses/musl-COPYRIGHT.txt": "system/lib/libc/musl/COPYRIGHT",
    "web/licenses/LLVM-LICENSE.txt": "system/lib/libcxx/LICENSE.TXT",
    "web/licenses/dlmalloc-LICENSE.txt": None,
}


def read_rows(text: str) -> list[tuple[str, str, str | None]]:
    """(path, version, licence file or None) of every table row whose first cell is a path."""
    rows = []
    for line in text.splitlines():
        match = ROW.match(line)
        if not match:
            continue
        cells = [cell.strip() for cell in line.strip().strip("|").split("|")]
        licence = None
        if len(cells) > LICENCE_CELL:
            found = CELL_PATH.search(cells[LICENCE_CELL])
            licence = found.group(1) if found else None
        rows.append((match.group(1), cells[VERSION_CELL] if len(cells) > VERSION_CELL else "", licence))
    return rows


def required_paths(root: Path) -> list[str]:
    """The paths that must have a row."""
    required = []
    external = root / "external"
    if external.is_dir():
        old = OLD_SUBMODULE.as_posix()
        required += [f"external/{d.name}" for d in sorted(external.iterdir()) if d.is_dir() and f"external/{d.name}" != old]
    modules = root / "src" / "Modules"
    if modules.is_dir():
        for module in sorted(modules.iterdir()):
            if module.is_dir() and not (module / "CLAUDE.md").exists():
                required.append(f"src/Modules/{module.name}")
    fonts = root / "assets" / "fonts"
    if fonts.is_dir():
        required += [f"assets/fonts/{f.name}" for f in sorted(fonts.iterdir()) if f.suffix.lower() in FONT_SUFFIXES]
    src = root / "src"
    if src.is_dir():
        vendored_modules = {p for p in required if p.startswith("src/Modules/")}
        for path in sorted(src.rglob("*")):
            if path.suffix not in SOURCE_SUFFIXES or not path.is_file():
                continue
            relative = path.relative_to(root).as_posix()
            if any(relative.startswith(module + "/") for module in vendored_modules):
                continue
            with path.open(encoding="utf-8", errors="replace") as handle:
                head = [handle.readline() for _ in range(VENDORED_HEAD_LINES)]
            if any(VENDORED_MARK.search(line) for line in head):
                required.append(relative)
    return required


def in_missing_submodule(root: Path, relative: str) -> bool:
    """Whether `relative` lies in a folder that is there but empty: a git submodule that is not checked out (SDL_image's own
    submodules may be missing). Its rows cannot be checked there and are left alone."""
    path = root / relative
    while path != root:
        if path.is_dir():
            return not any(path.iterdir())
        path = path.parent
    return False


def check_sdk_copies(root: Path, rows: list[tuple[str, str, str | None]], emsdk: Path) -> list[str]:
    """The rows and the files of the copied SDK licences against the pinned version; a tree without the copies has nothing to hold."""
    problems = []
    pinned = re.compile(rf"\bemsdk {re.escape(EMSDK_VERSION)}(?!\.?\d)")
    for path, version, licence in rows:
        if licence in SDK_LICENCE_COPIES and (root / licence).is_file() and not pinned.search(version):
            problems.append(f"{path}: the row of {licence} does not say emsdk {EMSDK_VERSION}")
    if read_installed_version(emsdk) != EMSDK_VERSION:
        return problems
    for copy, source in SDK_LICENCE_COPIES.items():
        if source is None or not (root / copy).is_file():
            continue
        original = emsdk / VERSION_FILE.parent / source
        if not original.is_file() or original.read_text(encoding="utf-8") != (root / copy).read_text(encoding="utf-8"):
            problems.append(f"{copy}: differs from {original.as_posix()} of the installed SDK, copy it again")
    return problems


def check(root: Path, emsdk: Path | None = None) -> list[str]:
    """`emsdk`: the installed SDK the licence copies are compared with (default: the machine's, of the pinned version)."""
    notices = root / NOTICES
    if not notices.is_file():
        return [f"{NOTICES} is missing"]
    rows = read_rows(notices.read_text(encoding="utf-8"))
    problems = []
    listed = {path for path, _, _ in rows}
    for path in required_paths(root):
        # A folder is covered by its own row or by rows of folders inside it (EABase lists EABase and EASTL)
        if path not in listed and not any(other.startswith(path + "/") for other in listed):
            problems.append(f"{path}: no row in {NOTICES}")
    for path, _, licence in rows:
        if not in_missing_submodule(root, path) and not (root / path).exists():
            problems.append(f"{path}: the row's path does not exist")
        if licence is not None and not in_missing_submodule(root, licence) and not (root / licence).is_file():
            problems.append(f"{path}: the licence file {licence} does not exist")
    return problems + check_sdk_copies(root, rows, emsdk or sdk_dir())


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--root", default=Path(__file__).resolve().parents[2], type=Path, help="the engine folder")
    args = parser.parse_args(argv)
    problems = check(args.root)
    for problem in problems:
        print(problem)
    if not problems:
        print(f"{NOTICES}: ok")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
