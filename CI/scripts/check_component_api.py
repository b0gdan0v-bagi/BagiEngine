#!/usr/bin/env python3
"""Holds that no public method of an engine component is left out of the script API without a word (`.claude/rules/reflection-module.md`).

Every public method of a component is `BE_FUNCTION` (a script calls it) or `BE_CPP_ONLY("reason")`. A component is a class or struct
whose base chain reaches `IComponent`, `IComponent` itself included; bases are taken by name from every header of `src/Modules/`,
vendored folders aside. The rules, by id:

- `unmarked`: a public method with neither marker.
- `reason`: `BE_CPP_ONLY` without a non-empty string literal.
- `both`: the two markers on one declaration.
- `stray`: `BE_CPP_ONLY` on something this script does not check, where it would say nothing.

Not checked: constructors, destructors, operators, `static`, `override` / `final`, `= delete`, a method with a `PassKey<...>`
parameter, friends, anything not `public` and the members of nested types.

    python3 CI/scripts/check_component_api.py --root .

Output: `path:line: [rule] message` per finding, the line of the declaration, and a last line with the count. Exit code 0 when clean,
1 with findings, 2 on a bad argument or a header it cannot read or understand. `--dir <path>` (relative to `--root`, repeatable)
reports only those folders; bases are still learned from all. Standard library only; comments, strings, braces and parameter lists
are read by the generator's own helpers (`CI/meta_generator/core/parser.py`).
"""

from __future__ import annotations

import argparse
import bisect
import os
import re
import sys
from dataclasses import dataclass
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "meta_generator"))

# The generator's readers of source text, so both agree on what is a comment, a string and a parameter list
from core.parser import _blank, _directive_ranges, _field_head, _find_matching_brace, _find_parameter_list, _mask_source  # noqa: E402

EXIT_OK, EXIT_FINDINGS, EXIT_ERROR = 0, 1, 2

MODULES = "src/Modules"
ROOT_COMPONENT = "IComponent"
VENDORED = frozenset({"EABase", "box2d", "JoltPhysics", "Luau", "fmt", "imgui", "pugixml", "RmlUi", "stb", "dr_libs", "tracy", "basisu"})
HEADER_SUFFIXES = (".h", ".hpp")

CLASS_KEY = re.compile(r"\b(class|struct|union)\b")
NOT_A_DEFINITION = re.compile(r"\b(?:enum|friend)\s*$")
IDENTIFIER = re.compile(r"[A-Za-z_]\w*")
ACCESS = re.compile(r"(public|protected|private)\s*:(?!:)")
# A macro call that stands where a declaration starts: `BE_CLASS(X)` and the like end without ';'
MACRO_CALL = re.compile(r"([A-Z][A-Z0-9_]{2,})\s*\(")
CPP_ONLY = re.compile(r"\bBE_CPP_ONLY\b")
FUNCTION = re.compile(r"\bBE_FUNCTION\b")
MARKER_WITH_ARGUMENTS = re.compile(r"\b(?:BE_CPP_ONLY|BE_FIELD_ATTRS)\b")
MARKER_WORD = re.compile(r"\b(?:BE_FUNCTION|BE_REFLECT_FIELD|BE_EVENT_FIELD)\b")
LEADING_MARKER = re.compile(r"(?:BE_CPP_ONLY|BE_FUNCTION)\b")
ATTRIBUTE = re.compile(r"\[\[.*?\]\]", re.DOTALL)
TEMPLATE = re.compile(r"\s*template\s*<")
ARRAY_BOUND = re.compile(r"\[[^\[\]]*\]")
# What stands between the first parentheses of a function pointer member: `void (*_callback)(int);`
FUNCTION_POINTER = re.compile(r"\s*(?:[\w:]+::\s*)?[*&]+\s*(?:const\s+)?\w*\s*")
NOT_A_METHOD = re.compile(r"\s*(?:friend|using|typedef|static_assert)\b|.*\bfriend\b", re.DOTALL)
STRING_LITERALS = re.compile(r'\s*(?:"[ \n]*"\s*)+')


class HeaderError(ValueError):
    """A header the script cannot read or whose shape it does not know."""


@dataclass
class ClassDef:
    key: str
    name: str
    bases: list[str]
    start: int
    open: int
    close: int
    nested: bool = False


class Source:
    """One header: its raw text, and the same text with comments, literal contents and preprocessor lines blanked."""

    def __init__(self, path: Path, rel: str):
        self.rel = rel
        try:
            self.raw = path.read_text(encoding="utf-8")
        except (OSError, UnicodeDecodeError) as error:
            raise HeaderError(f"cannot read {path}: {error}") from error
        text = _mask_source(self.raw)
        for start, end in _directive_ranges(text):
            text = text[:start] + _blank(text[start:end]) + text[end:]
        self.text = text
        self._line_starts = [0] + [found.end() for found in re.finditer("\n", text)]
        self.classes = find_classes(text)

    def line(self, pos: int) -> int:
        return bisect.bisect_right(self._line_starts, pos)


def skip_blanks(text: str, pos: int) -> int:
    while pos < len(text) and text[pos].isspace():
        pos += 1
    return pos


def skip_group(text: str, pos: int, opener: str, closer: str) -> int:
    """Index past the *closer* that matches the *opener* at *pos*; inside angle brackets a parenthesised part counts as one."""
    depth = 0
    parens = 0
    for i in range(pos, len(text)):
        char = text[i]
        if opener == "<" and char in "()":
            parens += 1 if char == "(" else -1
        elif parens == 0 and char == opener:
            depth += 1
        elif parens == 0 and char == closer:
            depth -= 1
            if depth == 0:
                return i + 1
    return len(text)


def split_top(text: str) -> list[str]:
    """*text* split at the commas outside angle brackets and parentheses."""
    parts, depth, last = [], 0, 0
    for i, char in enumerate(text):
        if char in "<(":
            depth += 1
        elif char in ">)":
            depth -= 1
        elif char == "," and depth == 0:
            parts.append(text[last:i])
            last = i + 1
    parts.append(text[last:])
    return parts


def base_name(clause: str) -> str:
    """`public virtual A::B<C>` -> `B`."""
    head = clause.split("<", 1)[0]
    words = IDENTIFIER.findall(head)
    return words[-1] if words else ""


def read_class_head(text: str, pos: int) -> tuple[str, list[str], int] | None:
    """(name, base names, index of the '{') of the definition whose class key ends at *pos*, or None when it defines nothing."""
    name = ""
    pos = skip_blanks(text, pos)
    while pos < len(text):
        if text.startswith("[[", pos):
            end = text.find("]]", pos)
            pos = len(text) if end < 0 else end + 2
        elif text.startswith("::", pos):
            pos += 2
        elif text[pos] == "<":
            pos = skip_group(text, pos, "<", ">")
        elif word := IDENTIFIER.match(text, pos):
            pos = skip_blanks(text, word.end())
            if pos < len(text) and text[pos] == "(":  # alignas(...), an export macro with arguments
                pos = skip_group(text, pos, "(", ")")
            elif word.group() != "final":
                name = word.group()
        else:
            break
        pos = skip_blanks(text, pos)
    if pos >= len(text):
        return None
    if text[pos] == "{":
        return name, [], pos
    if text[pos] != ":":
        return None
    depth = 0
    for end in range(pos + 1, len(text)):
        char = text[end]
        if char in "<(":
            depth += 1
        elif char in ">)":
            depth -= 1
        elif char == ";" and depth <= 0:
            return None
        elif char == "{" and depth <= 0:
            return name, [base for base in map(base_name, split_top(text[pos + 1:end])) if base], end
    return None


def find_classes(text: str) -> list[ClassDef]:
    classes: list[ClassDef] = []
    for key in CLASS_KEY.finditer(text):
        if NOT_A_DEFINITION.search(text, max(0, key.start() - 32), key.start()):
            continue
        head = read_class_head(text, key.end())
        if not head:
            continue
        name, bases, open_at = head
        nested = any(outer.open < open_at < outer.close for outer in classes)
        classes.append(ClassDef(key.group(1), name, bases, key.start(), open_at, _find_matching_brace(text, open_at) - 1, nested))
    return classes


def component_names(sources: list[Source]) -> set[str]:
    derived: dict[str, set[str]] = {}
    defined = False
    for source in sources:
        for cls in source.classes:
            defined = defined or cls.name == ROOT_COMPONENT
            for base in cls.bases:
                derived.setdefault(base, set()).add(cls.name)
    if not defined:
        raise HeaderError(f"no class {ROOT_COMPONENT} in the headers of {MODULES}")
    found, pending = {ROOT_COMPONENT}, [ROOT_COMPONENT]
    while pending:
        for name in derived.get(pending.pop(), ()):
            if name not in found:
                found.add(name)
                pending.append(name)
    return found


def strip_decorations(code: str) -> str:
    """*code* with the markers, attributes and template headers blanked: what is left is the C++ declaration itself."""
    while found := MARKER_WITH_ARGUMENTS.search(code):
        end = skip_blanks(code, found.end())
        end = skip_group(code, end, "(", ")") if end < len(code) and code[end] == "(" else found.end()
        code = code[:found.start()] + _blank(code[found.start():end]) + code[end:]
    for pattern in (MARKER_WORD, ATTRIBUTE):
        code = pattern.sub(lambda match: _blank(match.group()), code)
    while found := TEMPLATE.match(code):
        end = skip_group(code, found.end() - 1, "<", ">")
        code = _blank(code[:end]) + code[end:]
    return code


def parameter_list(code: str) -> tuple[int, int, str] | None:
    """(open, close, text before) of the parameter list of *code*, or None for what declares no function."""
    head = _field_head(code)
    head = ARRAY_BOUND.sub(lambda match: _blank(match.group()), head)
    located = _find_parameter_list(head)
    if not located or FUNCTION_POINTER.fullmatch(head, located[0] + 1, located[1]):
        return None
    return located


def is_function_body(before_brace: str) -> bool:
    """Whether the '{' after *before_brace* opens a function body, and not an initialiser or a type."""
    code = strip_decorations(before_brace).rstrip()
    if re.search(r"\boperator\b", code):
        return True
    head = _field_head(code)
    if code[len(head):].startswith("="):
        return False
    located = parameter_list(code)
    if not located:
        return False
    # In a member initialiser list `_a{1}` follows a name, the body follows `)` or `}`
    in_initialisers = re.search(r"(?<!:):(?!:)", code[located[1] + 1:])
    return not (in_initialisers and (code[-1].isalnum() or code[-1] in "_>"))


def method_name(code: str, class_name: str) -> str | None:
    """The name of the method the declaration *code* declares, or None when it is none or is left out by rule."""
    code = strip_decorations(code)
    if NOT_A_METHOD.match(code) or re.search(r"\boperator\b", code):
        return None
    located = parameter_list(code)
    if not located:
        return None
    paren_open, paren_close, before = located
    found = re.search(r"[A-Za-z_]\w*$", before.rstrip())
    name = found.group() if found else before.strip()
    prefix = before.rstrip()[:found.start()] if found else ""
    if name == class_name or prefix.rstrip().endswith("~") or re.search(r"\bstatic\b", prefix):
        return None
    tail = code[paren_close + 1:]
    if re.search(r"\boverride\b|\bfinal\b|=\s*delete\b", tail) or re.search(r"\bPassKey\s*<", code[paren_open:paren_close]):
        return None
    return name


def read_declaration(source: Source, pos: int, stop: int) -> tuple[int, int]:
    """(end of the text of the declaration at *pos*, where the next one starts), inside a class body that ends at *stop*."""
    text = source.text
    depth = 0
    i = pos
    while i < stop:
        char = text[i]
        if char in "([":
            depth += 1
        elif char in ")]":
            depth -= 1
        elif char == "{":
            end = _find_matching_brace(text, i)
            if depth == 0 and is_function_body(text[pos:i]):
                after = skip_blanks(text, end)
                return i, after + 1 if after < stop and text[after] == ";" else end
            i = end
            continue
        elif char == "}":
            break
        elif char == ";" and depth == 0:
            return i, i + 1
        i += 1
    raise HeaderError(f"{source.rel}:{source.line(pos)}: cannot tell where this declaration ends")


def declarations(source: Source, cls: ClassDef):
    """Yields (start, end, is public) of every declaration directly in the body of *cls*."""
    text = source.text
    public = cls.key != "class"
    pos = cls.open + 1
    while (pos := skip_blanks(text, pos)) < cls.close:
        start = pos
        while marker := LEADING_MARKER.match(text, pos):
            pos = skip_blanks(text, marker.end())
            if marker.group() == "BE_CPP_ONLY" and text.startswith("(", pos):
                pos = skip_blanks(text, skip_group(text, pos, "(", ")"))
        if access := ACCESS.match(text, pos):
            public = access.group(1) == "public"
            pos = access.end()
            continue
        macro = MACRO_CALL.match(text, pos)
        if macro and macro.group(1) not in ("BE_CPP_ONLY", "BE_FIELD_ATTRS"):
            pos = skip_group(text, macro.end() - 1, "(", ")")
            if macro.group(1) in ("BE_CLASS", "BE_EVENT"):
                public = True  # both macros end in `public:`
            continue
        if pos >= cls.close:
            return
        end, pos = read_declaration(source, pos, cls.close)
        yield start, end, public


def has_reason(source: Source, after_marker: int) -> bool:
    text = source.text
    opened = skip_blanks(text, after_marker)
    if not text.startswith("(", opened):
        return False
    closed = skip_group(text, opened, "(", ")") - 1
    inside = slice(opened + 1, closed)
    if not STRING_LITERALS.fullmatch(text[inside]):
        return False
    quotes = [i for i in range(inside.start, inside.stop) if text[i] == '"']
    return any(source.raw[begin + 1:end].strip() for begin, end in zip(quotes[::2], quotes[1::2]))


def check_source(source: Source, components: set[str]) -> list[tuple[int, str, str]]:
    """(line, rule, message) of the findings of one header."""
    problems: list[tuple[int, str, str]] = []
    claimed: set[int] = set()
    for cls in source.classes:
        if cls.nested or cls.name not in components:
            continue
        for start, end, public in declarations(source, cls):
            code = source.text[start:end]
            name = method_name(code, cls.name) if public else None
            if name is None:
                continue
            line = source.line(start)
            method = f"{cls.name}::{name}"
            markers = [start + found.start() for found in CPP_ONLY.finditer(code)]
            claimed.update(markers)
            exposed = FUNCTION.search(code)
            if markers and exposed:
                problems.append((line, "both", f"{method} has BE_FUNCTION and BE_CPP_ONLY: keep one"))
            elif not markers and not exposed:
                problems.append((line, "unmarked", f'{method} has neither BE_FUNCTION nor BE_CPP_ONLY("reason")'))
            if any(not has_reason(source, marker + len("BE_CPP_ONLY")) for marker in markers):
                problems.append((line, "reason", f'{method}: BE_CPP_ONLY needs a reason, a non-empty string literal'))
    for found in CPP_ONLY.finditer(source.text):
        if found.start() not in claimed:
            problems.append((source.line(found.start()), "stray", "BE_CPP_ONLY on what is no checked method: remove it"))
    return sorted(problems)


def headers(root: Path):
    modules = root / MODULES
    if not modules.is_dir():
        raise HeaderError(f"{modules} is not a folder")
    for folder, subfolders, files in os.walk(modules):
        if Path(folder) == modules:
            subfolders[:] = [name for name in subfolders if name not in VENDORED]
        subfolders.sort()
        for name in sorted(files):
            if name.endswith(HEADER_SUFFIXES):
                path = Path(folder) / name
                yield path, path.relative_to(root).as_posix()


def check(root: Path, folders: list[str]) -> list[str]:
    sources = [Source(path, rel) for path, rel in headers(root)]
    components = component_names(sources)
    return [
        f"{source.rel}:{line}: [{rule}] {message}"
        for source in sources
        if not folders or any(source.rel.startswith(folder) for folder in folders)
        for line, rule, message in check_source(source, components)
    ]


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--root", default=".", type=Path, help="the repository root")
    parser.add_argument("--dir", action="append", default=[], help="report only this folder, relative to the root; repeatable")
    try:
        args = parser.parse_args(argv)
    except SystemExit as error:
        return EXIT_ERROR if error.code else EXIT_OK
    if not args.root.is_dir():
        print(f"--root {args.root} is not a folder", file=sys.stderr)
        return EXIT_ERROR
    root = args.root.resolve()
    folders = []
    for name in args.dir:
        folder = (root / name).resolve()
        if not folder.is_dir() or not folder.is_relative_to(root):
            print(f"--dir {name} is not a folder of {root}", file=sys.stderr)
            return EXIT_ERROR
        folders.append(folder.relative_to(root).as_posix().rstrip("/") + "/")
    try:
        problems = check(root, folders)
    except HeaderError as error:
        print(error, file=sys.stderr)
        return EXIT_ERROR
    for problem in problems:
        print(problem)
    if problems:
        print(f"{len(problems)} component API finding(s) to fix")
    return EXIT_FINDINGS if problems else EXIT_OK


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
