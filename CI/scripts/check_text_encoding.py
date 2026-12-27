#!/usr/bin/env python3
"""Refuses Python that reads or writes text in the encoding of the locale.

On Windows that is a legacy code page: a pipe to a program that writes UTF-8 (git, the todo CLI, a compiler) then garbles or drops
what it says, and a character the page lacks ends the script with a traceback. So a call that turns on text mode (`text=True`,
`universal_newlines=True`), and a `read_text` or `write_text`, names its `encoding`.

    python3 CI/scripts/check_text_encoding.py --root .     # the check (ctest BagiTextEncoding)

Scanned: the tracked `*.py` of `ROOTS`, so an untracked file is not seen; a `tests/` folder is left out, and so is `EXEMPT`, each
with its reason (a path that ends with `/` is a folder). Exit code 0 when clean, 1 with findings, 2 on a bad argument or when git
cannot list the files. Standard library only.
"""

from __future__ import annotations

import argparse
import ast
import subprocess
import sys
from pathlib import Path

EXIT_OK, EXIT_FINDINGS, EXIT_ERROR = 0, 1, 2

ROOTS = ("tools", "CI", "docs")
TEXT_MODE_KEYWORDS = ("text", "universal_newlines")
# The method and how many arguments it takes before `encoding` when that one is passed by position
FILE_METHODS = {"read_text": 0, "write_text": 1}

_OTHER_COMPUTER = "the Windows computer's folder, which this check's owner does not edit"
EXEMPT = {
    "CI/meta_generator/": _OTHER_COMPUTER,
    "tools/artgen/": _OTHER_COMPUTER,
    "tools/export/": _OTHER_COMPUTER,
    "tools/migrate/": _OTHER_COMPUTER,
    "tools/newapp/": _OTHER_COMPUTER,
    "tools/schema/": _OTHER_COMPUTER,
    "tools/tables/": _OTHER_COMPUTER,
    "tools/vscode/": _OTHER_COMPUTER,
    "tools/todo/bagitodo_cli.py": "a copy of BagiTodo's loader, fixed there and never edited here",
}


def exempt(path: str) -> bool:
    return any(path.startswith(entry) if entry.endswith("/") else path == entry for entry in EXEMPT)


def scanned(path: str) -> bool:
    return "tests" not in path.split("/")[:-1] and not exempt(path)


def findings(source: str) -> list[tuple[int, str]]:
    """`(line, what is wrong)` of each refused call. A `text=` that is not the constant True is some other function's argument."""
    found = []
    for node in ast.walk(ast.parse(source)):
        if not isinstance(node, ast.Call) or any(keyword.arg == "encoding" for keyword in node.keywords):
            continue
        for keyword in node.keywords:
            if keyword.arg in TEXT_MODE_KEYWORDS and isinstance(keyword.value, ast.Constant) and keyword.value.value is True:
                found.append((node.lineno, f"{keyword.arg}=True without encoding"))
        method = node.func.attr if isinstance(node.func, ast.Attribute) else ""
        if method in FILE_METHODS and len(node.args) <= FILE_METHODS[method]:
            found.append((node.lineno, f"{method} without encoding"))
    return sorted(found)


def tracked_files(root: Path) -> list[str]:
    done = subprocess.run(["git", "-C", str(root), "ls-files", "-z", "--", *ROOTS], capture_output=True, check=True)
    return [path for path in done.stdout.decode("utf-8", "surrogateescape").split("\0") if path.endswith(".py")]


def check(root: Path, files: list[str]) -> list[str]:
    problems = []
    for path in filter(scanned, files):
        file = root / path
        if not file.is_file():
            continue
        try:
            found = findings(file.read_text(encoding="utf-8-sig"))
        except (SyntaxError, ValueError) as error:
            problems.append(f"{path}: cannot be parsed: {error}")
            continue
        problems += [f"{path}:{line}: {what}" for line, what in found]
    return problems


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--root", default=".", type=Path, help="the repository root")
    try:
        args = parser.parse_args(argv)
    except SystemExit as error:
        return EXIT_ERROR if error.code else EXIT_OK
    try:
        files = tracked_files(args.root)
    except (OSError, subprocess.CalledProcessError) as error:
        print(f"git cannot list the files of --root {args.root}: {error}", file=sys.stderr)
        return EXIT_ERROR
    problems = check(args.root, files)
    for problem in problems:
        print(problem)
    if problems:
        print(f'{len(problems)} call(s) to give encoding="utf-8" (and errors="replace" for the output of another program)')
    return EXIT_FINDINGS if problems else EXIT_OK


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
