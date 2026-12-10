"""The tree of the bytes of a `.wasm`: the file, its sections, and under `code` the functions by namespace, class and function. Standard
library only, Python 3.10+. The namespaces are read from the demangled names, nothing is hard-coded.

`split_name` turns one demangled name into (path, leaf) in these steps, in this order:

1. A name that is still mangled (`_Z...`) or a `func[<index>]` has no path: `build_tree` files it under `(not demangled)` or
   `(unnamed)`.
2. A prefix of the demangler (`vtable for `, `typeinfo for `, `typeinfo name for `, `VTT for `, `construction vtable for `,
   `non-virtual thunk to `, `virtual thunk to `, `covariant return thunk to `, `guard variable for `, `reference temporary [#N] for `)
   is cut off and put back in front of the leaf, so the thing sits next to the code it belongs to. What follows the first five (the
   vtable and typeinfo ones) is a class: all of its components are the path, and the leaf is `<prefix><class name>`.
3. The rest is read from the left, only at depth 0 of `<>`, `()`, `[]`, `{}` and `'...'`, so a template argument or a parameter is never
   split. `::` ends a component. A space before the function's own name ends a return type (`void ns::f<int>(int)`), so what was read
   so far is dropped, and so is a `decltype(...)` in it. `(anonymous namespace)` is a name. `operator` at the start of a
   component takes its symbol (`<<`, `()`, `->`, `new[]`) or, for a conversion, its type up to the parameter list, so the `<` of `operator<` opens no template.
4. The first parameter list at depth 0 ends the path: the components before the one it follows are namespaces and classes, and the
   leaf is that component and everything after it (` const`, ` (.cold)`, and for a function-local name `f()::$_0` or
   `f()::'lambda'()::operator()() const` the local part), so a local name stays with its enclosing function. A name with no parameter
   list (a variable, a type) is a leaf of its last component's parent.
5. A name with no `::` at all is filed by what it is: `__cxx_global_var_init.N`, `__cxx_global_array_dtor` and `_GLOBAL__sub_I_<file>`
   under `(static init)`, the rest (C functions, runtime, a C++ function of the global namespace) under `(C and runtime)`.

The top of the tree is the file with `code`, `data`, every other section by its name and `(headers)`: the leaves add up to the file
size, and `build_tree` raises `WasmError` when they do not.
"""

from __future__ import annotations

import re
from dataclasses import dataclass, field
from pathlib import Path
from typing import Mapping

from wasm_reader import CODE_SECTION_ID, HEADER_SIZE, WasmError, WasmModule

JSON_FORMAT = 1

CODE_NODE = "code"
HEADERS_NODE = "(headers)"
C_NODE = "(C and runtime)"
STATIC_INIT_NODE = "(static init)"
UNNAMED_NODE = "(unnamed)"
NOT_DEMANGLED_NODE = "(not demangled)"
DEFAULT_FILE_NAME = "module.wasm"

MANGLED_PREFIX = "_Z"
UNNAMED_PREFIX = "func["
STATIC_INIT_PREFIXES = ("__cxx_global_var_init", "__cxx_global_array_dtor", "_GLOBAL__sub_I_")

# The demangler's words for what belongs to a class; after these the whole name is the path
CLASS_PREFIXES = ("construction vtable for ", "typeinfo name for ", "typeinfo for ", "vtable for ", "VTT for ")
FUNCTION_PREFIXES = ("non-virtual thunk to ", "virtual thunk to ", "covariant return thunk to ", "guard variable for ")
REFERENCE_TEMPORARY = re.compile(r"reference temporary(?: #\d+)? for ")
CONSTRUCTION_VTABLE = "construction vtable for "
CONSTRUCTION_SEPARATOR = "-in-"

ANONYMOUS_NAMESPACE = "(anonymous namespace)"
OPERATOR_WORD = "operator"
DECLTYPE_WORD = "decltype"
# Longest first: `operator<<<char>` is `<<` and the arguments `<char>`
OPERATOR_SYMBOLS = (
    "<=>", "<<=", ">>=", "->*", "->", "<<", ">>", "<=", ">=", "==", "!=", "&&", "||", "++", "--", "+=", "-=", "*=", "/=", "%=",
    "^=", "&=", "|=", "<", ">", "+", "-", "*", "/", "%", "^", "&", "|", "~", "!", "=", ",",
)  # fmt: skip
OPERATOR_PAIRS = ("()", "[]")

CLOSERS = {"<": ">", "(": ")", "{": "}", "[": "]"}
GROUP_CHARS = re.compile(r"[<>(){}\[\]'-]")
HEAD_CHARS = re.compile(r"[:<({\['\x20]")
TYPE_CHARS = re.compile(r"[<({\[]")


@dataclass
class Node:
    """A node of the tree: `total` is its own bytes plus those of everything below, `count` the functions in that."""

    name: str
    total: int = 0
    count: int = 0
    self_bytes: int = 0
    children: dict[str, Node] = field(default_factory=dict)

    def add(self, path: list[str], size: int, functions: int = 0) -> None:
        """Puts `size` bytes (and `functions` functions) on the node at `path` below this one, making the nodes on the way."""
        node = self
        node.total += size
        node.count += functions
        for part in path:
            child = node.children.get(part)
            if child is None:
                child = node.children[part] = Node(part)
            child.total += size
            child.count += functions
            node = child
        node.self_bytes += size

    def sorted_children(self) -> list[Node]:
        return sorted(self.children.values(), key=lambda child: (-child.total, child.name))

    def to_json(self) -> dict:
        """The saved form of the tree rooted here (the whole file); `Node.from_json` reads it back. Children are by size, then name."""
        return {"format": JSON_FORMAT, "file": self.name, "size": self.total, "root": self._to_dict()}

    def _to_dict(self) -> dict:
        return {
            "name": self.name,
            "size": self.total,
            "count": self.count,
            "children": [child._to_dict() for child in self.sorted_children()],
        }

    @staticmethod
    def from_json(document: dict) -> Node:
        if not isinstance(document, dict) or document.get("format") != JSON_FORMAT:
            raise WasmError(f"not a wasm_size tree of format {JSON_FORMAT}")
        try:
            return Node._from_dict(document["root"])
        except (KeyError, TypeError) as error:
            raise WasmError(f"a wasm_size tree is missing {error}") from error

    @staticmethod
    def _from_dict(data: dict) -> Node:
        node = Node(data["name"], total=data["size"], count=data["count"])
        for item in data["children"]:
            child = Node._from_dict(item)
            node.children[child.name] = child
        node.self_bytes = node.total - sum(child.total for child in node.children.values())
        return node


def skip_group(text: str, pos: int) -> int:
    """The position after the group that opens at `pos` (`<`, `(`, `{`, `[` or a quote). Inside `()`, `{}`, `[]` a `<` or `>` is
    only text (`(1 > 2)`); inside `<>` every opener counts. An unclosed group runs to the end of the text."""
    if text[pos] == "'":
        stop = text.find("'", pos + 1)
        return len(text) if stop < 0 else stop + 1
    stack: list[str] = []
    while True:
        found = GROUP_CHARS.search(text, pos)
        if found is None:
            return len(text)
        char = found.group()
        pos = found.end()
        if char == "-":
            # The arrow of `operator->` or a trailing return type is no `>` that closes a template
            if text.startswith(">", pos):
                pos += 1
        elif char == "'":
            stop = text.find("'", pos)
            pos = len(text) if stop < 0 else stop + 1
        elif char in CLOSERS:
            if char != "<" or not stack or stack[-1] == "<":
                stack.append(char)
        elif stack and char == CLOSERS[stack[-1]]:
            stack.pop()
            if not stack:
                return pos


def is_identifier_char(text: str, pos: int) -> bool:
    return pos < len(text) and (text[pos].isalnum() or text[pos] == "_")


def skip_operator(text: str, pos: int) -> int:
    """The position after the name of the operator whose word `operator` ends at `pos`: its symbol, or for any other form
    (`new[]`, a conversion's type, `"" _x`) everything up to the parameter list."""
    for pair in OPERATOR_PAIRS:
        if text.startswith(pair, pos):
            return pos + len(pair)
    for symbol in OPERATOR_SYMBOLS:
        if text.startswith(symbol, pos):
            pos += len(symbol)
            # `operator<< <char>(...)`: the space before the template arguments belongs to the name
            if text.startswith(" <", pos):
                pos += 1
            return pos
    while True:
        found = TYPE_CHARS.search(text, pos)
        if found is None:
            return len(text)
        pos = found.start()
        if text[pos] == "(" and not text.startswith(ANONYMOUS_NAMESPACE, pos):
            return pos
        pos = skip_group(text, pos)


def strip_prefix(demangled: str) -> tuple[str, str]:
    """(the demangler's prefix, the rest), `("", demangled)` for a name without one."""
    for prefix in CLASS_PREFIXES + FUNCTION_PREFIXES:
        if demangled.startswith(prefix):
            return prefix, demangled[len(prefix) :]
    found = REFERENCE_TEMPORARY.match(demangled)
    if found:
        return found.group(), demangled[found.end() :]
    return "", demangled


def scan_head(text: str) -> tuple[list[tuple[int, int]], int | None]:
    """([(start, end) of each component of the name], the position of its parameter list or None). The components are the ones
    after the last return type; the last one is the function (or variable, or type) itself."""
    components: list[tuple[int, int]] = []
    start = pos = 0
    params = None
    while True:
        if pos == start and text.startswith(OPERATOR_WORD, pos) and not is_identifier_char(text, pos + len(OPERATOR_WORD)):
            pos = skip_operator(text, pos + len(OPERATOR_WORD))
        found = HEAD_CHARS.search(text, pos)
        if found is None:
            pos = len(text)
            break
        pos = found.start()
        char = text[pos]
        if char == ":":
            if text.startswith("::", pos):
                components.append((start, pos))
                pos += 2
                start = pos
            else:
                pos += 1
        elif char == " ":
            # Everything before is a return type (`void ns::f<int>(int)`): the name begins again
            components.clear()
            pos += 1
            start = pos
        elif char == "(":
            if text.startswith(ANONYMOUS_NAMESPACE, pos):
                pos += len(ANONYMOUS_NAMESPACE)
            elif text[start:pos] == DECLTYPE_WORD:
                pos = skip_group(text, pos)
            elif start == pos and text.startswith(("(*", "(&"), pos):
                # `bool (**ns::f<int>(int))(char)`: a function that returns a function pointer; its name is inside
                pos += 1
                while pos < len(text) and text[pos] in "*& ":
                    pos += 1
                start = pos
            else:
                params = pos
                break
        else:
            pos = skip_group(text, pos)
    components.append((start, pos))
    return components, params


def split_name(demangled: str) -> tuple[list[str], str]:
    """(the namespaces and classes, the leaf) of one demangled name, by the rules of the module's docstring. A name that has no
    path comes back with an empty path and itself as the leaf."""
    if demangled.startswith((MANGLED_PREFIX, UNNAMED_PREFIX)):
        return [], demangled
    prefix, text = strip_prefix(demangled)
    tail = ""
    if prefix == CONSTRUCTION_VTABLE:
        text, separator, rest = text.partition(CONSTRUCTION_SEPARATOR)
        tail = separator + rest
    components, params = scan_head(text)
    last_start, last_end = components[-1]
    if params is None:
        names = [text[start:end] for start, end in components]
        path = names if prefix in CLASS_PREFIXES else names[:-1]
        if len(names) == 1:
            return [], demangled
        leaf = prefix + text[last_start:last_end] + tail
    else:
        if last_start == params:
            # No name before the parameter list: a function that returns a function pointer
            return [], demangled
        path = [text[start:end] for start, end in components[:-1]]
        leaf = prefix + text[last_start:] + tail
    return [part for part in path if part], leaf


def flat_node(name: str, leaf: str) -> str:
    """The node under `code` of a function with no namespace."""
    if name.startswith(MANGLED_PREFIX):
        return NOT_DEMANGLED_NODE
    if name.startswith(UNNAMED_PREFIX):
        return UNNAMED_NODE
    if leaf.startswith(STATIC_INIT_PREFIXES):
        return STATIC_INIT_NODE
    return C_NODE


def uleb_size(value: int) -> int:
    return max(1, (value.bit_length() + 6) // 7)


def build_tree(module: WasmModule, names: Mapping[int, str], file_name: str = DEFAULT_FILE_NAME) -> Node:
    """The tree of `module`, `names` being the demangled name of each function index (`func[<index>]` for one that has none).
    Raises `WasmError` when the leaves do not add up to the size of the file."""
    root = Node(file_name)
    headers = HEADER_SIZE
    for section in module.sections:
        headers += section.header_size
        if section.id != CODE_SECTION_ID:
            root.add([section.name], section.payload_size)
            continue
        count_size = uleb_size(len(module.bodies))
        headers += count_size
        if sum(body.size for body in module.bodies) + count_size != section.payload_size:
            raise WasmError(f"offset {section.offset}: the function bodies do not add up to the code section")
        root.add([CODE_NODE], 0)
        for body in module.bodies:
            name = names.get(body.index) or f"{UNNAMED_PREFIX}{body.index}]"
            path, leaf = split_name(name)
            if not path:
                path = [flat_node(name, leaf)]
            root.add([CODE_NODE, *path, leaf], body.size, functions=1)
    root.add([HEADERS_NODE], headers)
    if root.total != module.size:
        raise WasmError(f"the tree holds {root.total} bytes of a file of {module.size}")
    return root
