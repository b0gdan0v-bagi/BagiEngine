#!/usr/bin/env python3
"""Holds what the generator cannot see in the editor command ids (`src/Widgets/EditorLayout/CLAUDE.md`, "Menus and categories").

`EditorCommands.h` declares every command id as `BE_EDITOR_COMMAND(kName, "id", CATEGORY = X);` and `CI/meta_generator` gathers the
markers into `GetGeneratedEditorCommands()`. The generator stops the configure on a marker it cannot read, but it reads markers only, so
this check closes two holes and says the first kind early. The rules, by id:

- `untagged`: an `inline constexpr auto kName = ...;` inside `namespace EditorCommandIds` that is no `BE_EDITOR_COMMAND`: the command has
  no category, and the generator never sees it.
- `category`: a `CATEGORY = X` that is no enumerator of the `CORE_ENUM(EditorCommandCategory, ...)` of the same header (the C++ compiler
  finds it later, in the generated file; this one names the marker's line).
- `marker`: a marker the generator cannot read (no `CATEGORY`, another option, an id that is no plain string literal, no closing
  parenthesis) or that sits inside a class. The generator stops on these too.

    python3 CI/scripts/check_editor_commands.py --root .

Output: `path:line: [rule] message` per finding and a last line with the count. Exit code 0 when clean, 1 with findings, 2 on a bad
argument or a header it cannot read or understand. `--header <path>` (relative to `--root`) names another header, for the tests.
Standard library only; the parser is the generator's own (`CI/meta_generator/core/parser.py`).
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "meta_generator"))

from core.parser import _mask_source, create_parser  # noqa: E402  (the masking is the generator's: one reading of comments and strings)

EXIT_OK, EXIT_FINDINGS, EXIT_ERROR = 0, 1, 2

DEFAULT_HEADER = "src/Widgets/EditorLayout/EditorCommands.h"
CATEGORY_ENUM = "EditorCommandCategory"
IDS_NAMESPACE = "EditorCommandIds"

ENUM = re.compile(r"\bCORE_ENUM\s*\(\s*" + CATEGORY_ENUM + r"\s*,\s*\w+\s*,")
NAMESPACE = re.compile(r"\bnamespace\s+" + IDS_NAMESPACE + r"\s*\{")
UNTAGGED = re.compile(r"\b(?:inline\s+)?constexpr\s+auto\s+(\w+)\s*=")
IDENTIFIER = re.compile(r"[A-Za-z_]\w*")


class HeaderError(ValueError):
    """A header the script cannot read or whose shape it does not know."""


def matching(text: str, start: int, opener: str, closer: str) -> int:
    """Index of the *closer* that matches the *opener* at *start*, or -1."""
    depth = 0
    for pos in range(start, len(text)):
        if text[pos] == opener:
            depth += 1
        elif text[pos] == closer:
            depth -= 1
            if depth == 0:
                return pos
    return -1


def line_of(text: str, pos: int) -> int:
    return text.count("\n", 0, pos) + 1


def enumerators(masked: str) -> set[str]:
    """The names of `CORE_ENUM(EditorCommandCategory, uint8_t, A, B, ...)`."""
    found = ENUM.search(masked)
    if not found:
        raise HeaderError(f"no CORE_ENUM({CATEGORY_ENUM}, ...) in the header")
    end = matching(masked, masked.index("(", found.start()), "(", ")")
    if end < 0:
        raise HeaderError(f"CORE_ENUM({CATEGORY_ENUM}, ...) has no closing parenthesis")
    return set(IDENTIFIER.findall(masked[found.end():end]))


def check(root: Path, header: str) -> list[str]:
    path = root / header
    try:
        raw = path.read_text(encoding="utf-8")
    except OSError as error:
        raise HeaderError(f"cannot read {path}: {error}") from error
    masked = _mask_source(raw)
    categories = enumerators(masked)

    ids = NAMESPACE.search(masked)
    if not ids:
        raise HeaderError(f"no namespace {IDS_NAMESPACE} in {header}")
    ids_end = matching(masked, ids.end() - 1, "{", "}")
    if ids_end < 0:
        raise HeaderError(f"namespace {IDS_NAMESPACE} has no closing brace")

    problems: list[tuple[int, str, str]] = []
    for untagged in UNTAGGED.finditer(masked, ids.end(), ids_end):
        problems.append((line_of(masked, untagged.start()), "untagged", (
            f"{untagged.group(1)} has no category: declare it as BE_EDITOR_COMMAND({untagged.group(1)}, \"id\", CATEGORY = <name>);")))

    parser = create_parser([], set())
    parser.parse_file(path)
    for command in parser.last_commands:
        if command.error:
            problems.append((command.line, "marker", command.error))
        elif command.category not in categories:
            problems.append((command.line, "category", (
                f"{command.name} names the category '{command.category}', which is no enumerator of {CATEGORY_ENUM}")))
    return [f"{header}:{line}: [{rule}] {message}" for line, rule, message in sorted(problems)]


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--root", default=".", type=Path, help="the repository root")
    parser.add_argument("--header", default=DEFAULT_HEADER, help="the header with the ids, relative to the root")
    try:
        args = parser.parse_args(argv)
    except SystemExit as error:
        return EXIT_ERROR if error.code else EXIT_OK
    if not args.root.is_dir():
        print(f"--root {args.root} is not a folder", file=sys.stderr)
        return EXIT_ERROR
    try:
        problems = check(args.root, args.header)
    except HeaderError as error:
        print(error, file=sys.stderr)
        return EXIT_ERROR
    for problem in problems:
        print(problem)
    if problems:
        print(f"{len(problems)} editor command finding(s) to fix")
    return EXIT_FINDINGS if problems else EXIT_OK


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
