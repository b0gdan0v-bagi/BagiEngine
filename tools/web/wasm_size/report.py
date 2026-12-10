"""The HTML page of the size report: one self-contained file (no network, no library) made from `report_template.html`, the two
scripts beside it and the tree as JSON.

The template holds markers of the form `/*@NAME@*/`, each replaced in one pass (what was put in is never read for a marker again):
`LAYOUT_JS` and `PAGE_JS` by the text of `report_layout.js` and `report_page.js`, `DATA_JSON` by the JSON of `Node.to_json()` (format
1, compact), `TITLE` by the file's name and size. The JSON sits inside `<script type="application/json">`, where the HTML parser
ends the element at the first `</script` and a `<!--` changes how the next `<script` is read, so every `<` in it is written as
`\\u003c` (a JSON string reads it back the same); `ensure_ascii` writes U+2028 and U+2029 and every non-ASCII character as an escape,
which the JavaScript of older engines would take for a line end inside a string. A script file that holds `</script` or `<!--`, or a
template that lacks a marker, is a `WasmError`, not a broken page.

The page holds one of two kinds of data, and `report_page.js` picks its mode by the key: the size tree of `build_report`
(`format: 1`) or the diff of two trees of `build_diff_report` (`diffFormat: 1`, `wasm_diff.to_json`). Both go through the same marker
pass and the same escaping.

`min_bytes` folds the small leaves (`fold_small_leaves`; for a diff `wasm_diff.fold_small_changes`) for a Debug file whose page would
be hundreds of MB; the totals do not change.
"""

from __future__ import annotations

import json
import re
from html import escape
from pathlib import Path

import wasm_diff
from wasm_reader import WasmError
from wasm_tree import Node

HERE = Path(__file__).resolve().parent
TEMPLATE_FILE = HERE / "report_template.html"
LAYOUT_FILE = HERE / "report_layout.js"
PAGE_FILE = HERE / "report_page.js"

MARKER = re.compile(r"/\*@([A-Z_]+)@\*/")
MARKER_NAMES = ("TITLE", "DATA_JSON", "LAYOUT_JS", "PAGE_JS")
# What ends or changes a script element when it appears in the text of the element (compared lower-cased)
SCRIPT_HAZARDS = ("</script", "<!--")

# A page above this is slow to open: `page_note` suggests `--min-bytes`
LARGE_PAGE_BYTES = 20_000_000
MEGABYTE = 1_000_000
# The `--min-bytes` that `page_note` suggests
FOLD_HINT_BYTES = 64


def _read_part(path: Path) -> str:
    try:
        return path.read_text(encoding="utf-8")
    except OSError as error:
        raise WasmError(f"cannot read {path}: {error.strerror or error}") from error


def _script_text(path: Path) -> str:
    text = _read_part(path)
    lowered = text.lower()
    for hazard in SCRIPT_HAZARDS:
        if hazard in lowered:
            raise WasmError(f"{path.name} holds {hazard!r}: it would end the script element of the page")
    return text


def folded_name(count: int, min_bytes: int) -> str:
    return f"({count} smaller than {min_bytes} bytes)"


def fold_small_leaves(node: Node, min_bytes: int) -> Node:
    """A copy of the tree in which the children that have no children of their own and are below `min_bytes` are one leaf
    `(N smaller than M bytes)` holding their sum and count. A node with children is never folded, however small. `node` is not
    changed."""
    copy = Node(node.name, total=node.total, count=node.count, self_bytes=node.self_bytes)
    folded_total = 0
    folded_count = 0
    folded_leaves = 0
    for child in node.sorted_children():
        if not child.children and child.total < min_bytes:
            folded_total += child.total
            folded_count += child.count
            folded_leaves += 1
        else:
            copy.children[child.name] = fold_small_leaves(child, min_bytes)
    if folded_leaves:
        name = folded_name(folded_leaves, min_bytes)
        copy.children[name] = Node(name, total=folded_total, count=folded_count, self_bytes=folded_total)
    return copy


def json_in_script(document: dict) -> str:
    """`document` as compact JSON that is safe inside a script element (see the module docstring)."""
    text = json.dumps(document, separators=(",", ":"), ensure_ascii=True)
    return text.replace("<", "\\u003c")


def data_json(tree: Node, min_bytes: int = 0) -> str:
    """The tree as JSON that is safe inside a script element."""
    shown = fold_small_leaves(tree, min_bytes) if min_bytes > 0 else tree
    return json_in_script(shown.to_json())


def _fill_template(title: str, data: str) -> str:
    template = _read_part(TEMPLATE_FILE)
    for name in MARKER_NAMES:
        if len(re.findall(rf"/\*@{name}@\*/", template)) != 1:
            raise WasmError(f"{TEMPLATE_FILE.name} must hold the marker /*@{name}@*/ exactly once")
    parts = {
        "TITLE": escape(title),
        "DATA_JSON": data,
        "LAYOUT_JS": _script_text(LAYOUT_FILE),
        "PAGE_JS": _script_text(PAGE_FILE),
    }

    def put(found: re.Match) -> str:
        if found.group(1) not in parts:
            raise WasmError(f"{TEMPLATE_FILE.name} holds the unknown marker {found.group(0)}")
        return parts[found.group(1)]

    return MARKER.sub(put, template)


def build_report(tree: Node, min_bytes: int = 0) -> str:
    """The page for `tree` (the whole file, as `build_tree` makes it)."""
    return _fill_template(f"{tree.name}, {tree.total:,} bytes", data_json(tree, min_bytes))


def build_diff_report(diff: wasm_diff.DiffNode, old_name: str, new_name: str, min_bytes: int = 0) -> str:
    """The page for the diff of two files, `diff` as `wasm_diff.diff_trees` makes it; `min_bytes` folds the changes below it."""
    shown = wasm_diff.fold_small_changes(diff, min_bytes) if min_bytes > 0 else diff
    document = wasm_diff.to_json(shown, old_name, new_name)
    title = f"{old_name} to {new_name}, {wasm_diff.format_delta(diff.delta)} bytes"
    return _fill_template(title, json_in_script(document))


def write_page(path: str | Path, page: str) -> int:
    """Writes `page` as UTF-8 and returns its size in bytes; an `OSError` is a `WasmError` that names the path."""
    data = page.encode("utf-8")
    try:
        with open(path, "wb") as out:
            out.write(data)
    except OSError as error:
        raise WasmError(f"cannot write {path}: {error.strerror or error}") from error
    return len(data)


def write_report(path: str | Path, tree: Node, min_bytes: int = 0) -> int:
    """`build_report` into the file `path` (UTF-8, `\\n` line ends); returns the size of the file in bytes."""
    return write_page(path, build_report(tree, min_bytes))


def page_note(page: str) -> str | None:
    """A one-line hint for a page that is slow to open, None for a normal one."""
    size = len(page.encode("utf-8"))
    if size <= LARGE_PAGE_BYTES:
        return None
    return f"the page is {size / MEGABYTE:.1f} MB; --min-bytes {FOLD_HINT_BYTES} folds the small functions"
