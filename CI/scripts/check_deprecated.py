#!/usr/bin/env python3
"""Lists the deprecated names of the tree that the last release already had: the ones a major release can remove.

An old name stays until the next major release, after a tagged release has carried its warning (`docs/guide/compatibility.md`,
"Deprecated names"). This reads the tracked C++ sources (`[[deprecated]]`) and CMake files (`message(DEPRECATION)`), vendored code
left out, in the working tree and at the release tag. A name is old when the release holds the same declared name with the same
message; the path is not compared, so a moved file keeps its age.

    python3 CI/scripts/check_deprecated.py --root .           # the report, against the highest vX.Y.Z tag merged into HEAD
    python3 CI/scripts/check_deprecated.py --root . --fail    # before a major release: exit 1 while anything is listed

Not seen: a name marked by a comment only (a forwarding header), a Python alias, a mark that a macro makes. Exit code 0 with the
report, 1 with `--fail` when something is listed, 2 on a bad argument, with no release tag or when git fails. Standard library only.
"""

from __future__ import annotations

import argparse
import re
import subprocess
import sys
from dataclasses import dataclass
from pathlib import Path
from typing import Optional

sys.path.insert(0, str(Path(__file__).resolve().parent))

from check_removed_names import VENDORED, tracked_files  # noqa: E402
from nostd import mask  # noqa: E402

EXIT_OK, EXIT_FOUND, EXIT_ERROR = 0, 1, 2

CPP_SUFFIXES = (".h", ".hpp", ".hh", ".hxx", ".inl", ".cpp", ".cc", ".cxx", ".mm", ".m", ".c")
CMAKE_SUFFIXES = (".cmake", ".cmake.in", "CMakeLists.txt")
RELEASE_TAG = re.compile(r"v(\d+)\.(\d+)\.(\d+)")

ATTRIBUTE = re.compile(r"\[\[((?:(?!\]\]).)*)\]\]", re.DOTALL)
DIRECTIVE = re.compile(r"^[ \t]*#(?:[^\n\\]|\\.|\\\n)*", re.MULTILINE)
QUOTED = re.compile(r'"([^"]*)"')
IDENTIFIER = re.compile(r"[A-Za-z_]\w*")
NAME_BEFORE = re.compile(r"([A-Za-z_]\w*)\s*$")
FUNCTION_POINTER = re.compile(r"\(\s*(?:\w+::)*[*&]\s*([A-Za-z_]\w*)")
OPERATOR_SYMBOL = re.compile(r"\s*(?:\(\s*\))?[^(]*")
# Words with a parenthesised argument that stands before the declared name
WITH_ARGUMENT = frozenset({"alignas", "decltype", "explicit", "__declspec", "__attribute__"})

CMAKE_COMMENT_OR_STRING = re.compile(r'(?P<comment>#\[(?P<level>=*)\[.*?\](?P=level)\]|#[^\n]*)|"(?:[^"\\]|\\.)*"', re.DOTALL)
CMAKE_DEPRECATION = re.compile(r'\bmessage\s*\(\s*DEPRECATION\b((?:"(?:[^"\\]|\\.)*"|[^)"])*)\)', re.IGNORECASE)
CMAKE_ARGUMENT = re.compile(r'"((?:[^"\\]|\\.)*)"|([^\s"]+)')
CMAKE_BLOCK = re.compile(r"(?<![\w])(?P<end>end)?(?:function|macro)\s*\(\s*(?P<name>\w*)", re.IGNORECASE)


@dataclass(frozen=True)
class Deprecation:
    path: str
    line: int
    name: str
    message: str

    @property
    def key(self) -> tuple[str, str]:
        return self.name, self.message

    def __str__(self) -> str:
        suffix = f": {self.message}" if self.message else ""
        return f"{self.path}:{self.line}: {self.name}{suffix}"


def blank(chunk: str) -> str:
    return "".join(ch if ch == "\n" else " " for ch in chunk)


def declared_after(code: str, start: int) -> Optional[str]:
    """The name of the declaration that begins at `start`: the last word outside template arguments before what ends its head."""
    angles = 0
    name: Optional[str] = None
    position = start
    while position < len(code):
        word = IDENTIFIER.match(code, position)
        if word:
            position = word.end()
            if word.group(0) == "operator":
                return " ".join(["operator", *OPERATOR_SYMBOL.match(code, position).group(0).split()])
            if angles == 0 and word.group(0) != "final":
                name = word.group(0)
            continue
        if code.startswith("::", position):
            position += 2
            continue
        char = code[position]
        if char == "<":
            angles += 1
        elif char == ">":
            angles = max(0, angles - 1)
        elif angles == 0 and char == "(" and name in WITH_ARGUMENT:
            depth = 0
            while position < len(code):
                depth += {"(": 1, ")": -1}.get(code[position], 0)
                if depth == 0:
                    break
                position += 1
            name = None
        elif angles == 0 and char == "(":
            pointer = FUNCTION_POINTER.match(code, position)
            return pointer.group(1) if pointer else name
        elif angles == 0 and char in "={;:[,}":
            return name
        position += 1
    return name


def cpp_deprecations(path: str, source: str) -> list[Deprecation]:
    # An `#if` between a mark and its declaration is no part of the declaration
    masked = DIRECTIVE.sub(lambda m: blank(m.group(0)), mask(source))
    attributes = list(ATTRIBUTE.finditer(masked))
    # Without any attribute, so that a neighbour such as `[[nodiscard]]` is no part of a declaration
    code = ATTRIBUTE.sub(lambda m: blank(m.group(0)), masked)
    found = []
    for attribute in attributes:
        mark = re.search(r"\bdeprecated\b\s*(\(([^)]*)\))?", attribute.group(1))
        if mark is None:
            continue
        message = ""
        if mark.group(1):
            first = attribute.start(1) + mark.start(2)
            last = attribute.start(1) + mark.end(2)
            message = "".join(source[first:last][m.start(1) : m.end(1)] for m in QUOTED.finditer(masked[first:last]))
        following = code[attribute.end() :].lstrip()
        before = NAME_BEFORE.search(code, 0, attribute.start())
        # `using Name [[deprecated]] =`, an enumerator or a variable: the name stands before the mark
        if before and following[:1] in ("=", ";", ",", "{", "}", "[", "(", ")"):
            name = before.group(1)
        else:
            name = declared_after(code, attribute.end())
        if name is None:
            name = " ".join(code[attribute.end() :].split())[:60]
        found.append(Deprecation(path, source.count("\n", 0, attribute.start()) + 1, name, message))
    return found


def cmake_deprecations(path: str, source: str) -> list[Deprecation]:
    code = CMAKE_COMMENT_OR_STRING.sub(lambda m: blank(m.group(0)) if m.group("comment") else m.group(0), source)
    found = []
    for call in CMAKE_DEPRECATION.finditer(code):
        blocks: list[str] = []
        for block in CMAKE_BLOCK.finditer(code, 0, call.start()):
            if not block.group("end"):
                blocks.append(block.group("name"))
            elif blocks:
                blocks.pop()
        message = "".join(m.group(1) if m.group(1) is not None else m.group(2) for m in CMAKE_ARGUMENT.finditer(call.group(1)))
        name = blocks[-1] if blocks else "message(DEPRECATION)"
        found.append(Deprecation(path, code.count("\n", 0, call.start()) + 1, name, message))
    return found


def deprecations(path: str, data: bytes) -> list[Deprecation]:
    source = data.decode("utf-8", errors="replace")
    if "deprecat" not in source.lower():
        return []
    return cmake_deprecations(path, source) if path.endswith(CMAKE_SUFFIXES) else cpp_deprecations(path, source)


def scanned(path: str) -> bool:
    return path.endswith(CPP_SUFFIXES + CMAKE_SUFFIXES) and not path.startswith(VENDORED)


def git(root: Path, *args: str, allowed: tuple[int, ...] = (0,)) -> bytes:
    done = subprocess.run(["git", "-C", str(root), *args], capture_output=True)
    if done.returncode not in allowed:
        raise subprocess.CalledProcessError(done.returncode, done.args, done.stdout, done.stderr)
    return done.stdout


def last_release(root: Path) -> Optional[str]:
    tags = git(root, "tag", "--merged", "HEAD", "--list", "v*").decode().split()
    releases = [(tuple(map(int, match.groups())), match.group(0)) for match in map(RELEASE_TAG.fullmatch, tags) if match]
    return max(releases)[1] if releases else None


def in_tree(root: Path) -> list[Deprecation]:
    found = []
    for path in tracked_files(root):
        file = root / path
        if scanned(path) and file.is_file():
            found += deprecations(path, file.read_bytes())
    return found


def in_release(root: Path, tag: str) -> list[Deprecation]:
    # Exit code 1 of `git grep` is "no file holds it"
    listed = git(root, "grep", "-l", "-z", "-I", "-i", "-F", "-e", "deprecat", tag, "--", allowed=(0, 1))
    found = []
    for entry in listed.decode("utf-8", errors="surrogateescape").split("\0"):
        path = entry.removeprefix(f"{tag}:")
        if scanned(path):
            found += deprecations(path, git(root, "show", f"{tag}:./{path}"))
    return found


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--root", default=".", type=Path, help="the repository root")
    parser.add_argument("--since", metavar="TAG", help="the release to compare with (default: the highest vX.Y.Z tag merged into HEAD)")
    parser.add_argument("--fail", action="store_true", help="exit 1 when something is listed")
    try:
        args = parser.parse_args(argv)
    except SystemExit as error:
        return EXIT_ERROR if error.code else EXIT_OK
    try:
        tag = args.since or last_release(args.root)
        if tag is None:
            print(f"no release tag vX.Y.Z is merged into HEAD of --root {args.root}; name one with --since", file=sys.stderr)
            return EXIT_ERROR
        released = {deprecation.key for deprecation in in_release(args.root, tag)}
        old = sorted((d for d in in_tree(args.root) if d.key in released), key=lambda d: (d.path, d.line))
    except (OSError, subprocess.CalledProcessError) as error:
        reason = getattr(error, "stderr", None)
        print(f"git failed on --root {args.root}: {reason.decode(errors='replace').strip() if reason else error}", file=sys.stderr)
        return EXIT_ERROR
    for deprecation in old:
        print(deprecation)
    print(f"{len(old)} deprecated name(s) that {tag} already had" if old else f"no deprecated name of the tree was already in {tag}")
    return EXIT_FOUND if old and args.fail else EXIT_OK


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
