#!/usr/bin/env python3
"""Writes a new BagiEngine app into a folder of its own: a running app with one scene, ready to configure and build.

    python3 tools/newapp/new_app.py <folder> --name <Name> --engine-link <engine checkout>

<folder> has to be missing, empty, or hold only `.git`. The app's `engine/` is a link to --engine-link (a symlink, on
Windows a junction) and the template is the `tools/newapp/template/` of that engine, so the template and the API match.
Then, in <folder>: `cmake --preset <preset>` and `cmake --build --preset <preset>`.

Python 3.10+, standard library only.
"""

from __future__ import annotations

import argparse
import os
import re
import sys
from pathlib import Path, PurePosixPath

EXIT_OK, EXIT_FAILED = 0, 1
LICENSES = ("mit", "apache-2.0", "beerware", "proprietary")
NAME_PATTERN = re.compile(r"[A-Z][A-Za-z0-9]{1,30}")

TEMPLATE_DIR = "tools/newapp/template"
# A text template ends in it, so that the engine's checks never read one as code or as a CLAUDE.md; every other file is
# copied byte for byte
TEXT_SUFFIX = ".in"
CRLF_SUFFIXES = (".bat", ".cmd", ".ps1")
# Names the template tree cannot carry as they are: git and Claude Code would act on them inside the engine
DOT_NAMES = {"gitignore": ".gitignore", "claude": ".claude"}
CONTENT_PLACEHOLDER = re.compile(r"@([A-Za-z][A-Za-z0-9_]*)@")
PATH_PLACEHOLDER = re.compile(r"__([A-Za-z][A-Za-z0-9]*)__")
CXX_SUFFIXES = (".h", ".cpp")
# clang-format keeps every include of <> in one sorted block, and where the app's own headers belong in it depends on its name
INCLUDE_BLOCK = re.compile(r"(?:^#include <[^>\n]+>\n)+", re.MULTILINE)

# The engine starts in the editor, an app has to start playing
EDITOR_MODE, PLAY_MODE = 'mode="Editor"', 'mode="Play"'


class NewAppError(Exception):
    pass


def read_text(path: Path) -> str:
    return path.read_text(encoding="utf-8")


def substitute(pattern: re.Pattern[str], text: str, values: dict[str, str], where: str) -> str:
    def replace(match: re.Match[str]) -> str:
        if match.group(1) not in values:
            raise NewAppError(f"{where}: unknown placeholder {match.group(0)}")
        return values[match.group(1)]

    return pattern.sub(replace, text)


def output_path(relative: PurePosixPath, values: dict[str, str]) -> str:
    """Where the template file @p relative goes in the app."""
    parts = [substitute(PATH_PLACEHOLDER, part, values, str(relative)) for part in relative.parts]
    parts[-1] = parts[-1].removesuffix(TEXT_SUFFIX)
    return "/".join(DOT_NAMES.get(part, part) for part in parts)


def render_template(template: Path, values: dict[str, str]) -> dict[str, bytes]:
    files: dict[str, bytes] = {}
    for source in sorted(template.rglob("*")):
        relative = PurePosixPath(source.relative_to(template).as_posix())
        # A dot name here is litter of a tool (.DS_Store): the template writes its own through DOT_NAMES
        if not source.is_file() or any(part.startswith(".") or part == "__pycache__" for part in relative.parts):
            continue
        target = output_path(relative, values)
        if relative.suffix != TEXT_SUFFIX:
            files[target] = source.read_bytes()
            continue
        text = substitute(CONTENT_PLACEHOLDER, read_text(source), values, str(relative))
        if target.endswith(CXX_SUFFIXES):
            text = INCLUDE_BLOCK.sub(lambda block: "".join(sorted(block[0].splitlines(keepends=True))), text)
        if target.endswith(CRLF_SUFFIXES):
            text = text.replace("\n", "\r\n")
        files[target] = text.encode("utf-8")
    return files


def engine_files(engine: Path) -> dict[str, bytes]:
    """What the app takes from the engine itself, so that the template holds no second copy of it."""
    attributes = read_text(engine / ".gitattributes")
    config = read_text(engine / "config" / "ApplicationConfig.xml")
    if EDITOR_MODE not in config:
        raise NewAppError(f"{engine / 'config' / 'ApplicationConfig.xml'}: no {EDITOR_MODE} to make {PLAY_MODE}")
    texts = {
        ".clang-format": read_text(engine / ".clang-format"),
        # A line from the root names a path of the engine
        ".gitattributes": "".join(line for line in attributes.splitlines(keepends=True) if not line.startswith("/")),
        ".claude/settings.json": read_text(engine / ".claude" / "settings.json"),
        "config/ApplicationConfig.xml": config.replace(EDITOR_MODE, PLAY_MODE, 1),
    }
    return {path: text.encode("utf-8") for path, text in texts.items()}


def check_target(folder: Path) -> None:
    if not folder.exists():
        return
    if not folder.is_dir() or any(entry.name != ".git" for entry in folder.iterdir()):
        raise NewAppError(f"{folder}: has to be missing, empty, or hold only .git")


def link_folder(source: Path, link: Path) -> None:
    if sys.platform == "win32":
        import _winapi

        # A junction needs neither Developer Mode nor an administrator
        _winapi.CreateJunction(str(source), str(link))
    else:
        os.symlink(source, link, target_is_directory=True)


def create_app(folder: Path, name: str, engine: Path) -> None:
    check_target(folder)
    engine = engine.resolve()
    template = engine / TEMPLATE_DIR
    if not template.is_dir():
        raise NewAppError(f"{engine}: no {TEMPLATE_DIR}, this engine branch cannot start an app")
    # Everything is rendered before the first write, so a bad template leaves nothing behind
    files = engine_files(engine) | render_template(template, {"Name": name})
    folder.mkdir(parents=True, exist_ok=True)
    for relative, data in files.items():
        path = folder / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
    link_folder(engine, folder / "engine")


def app_name(text: str) -> str:
    if not NAME_PATTERN.fullmatch(text):
        raise argparse.ArgumentTypeError(f"'{text}' does not match ^{NAME_PATTERN.pattern}$")
    return text


def parse_args(argv: list[str] | None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("folder", type=Path, help="the folder of the new app")
    parser.add_argument("--name", required=True, type=app_name, help="the app's name: Bagi<Name> is its executable")
    parser.add_argument("--engine-link", required=True, type=Path, metavar="DIR", help="the engine checkout engine/ links to")
    parser.add_argument("--license", choices=LICENSES, help="the app's licence")
    parser.add_argument("--holder", help="the copyright holder of the licence")
    parser.add_argument("--no-input", action="store_true", help="ask nothing")
    return parser.parse_args(argv)


def main(argv: list[str] | None = None) -> int:
    args = parse_args(argv)
    try:
        create_app(args.folder, args.name, args.engine_link)
    except (NewAppError, OSError) as error:
        print(f"new_app: {error}", file=sys.stderr)
        return EXIT_FAILED
    print(f"new_app: Bagi{args.name} is in {args.folder}")
    return EXIT_OK


if __name__ == "__main__":
    sys.exit(main())
