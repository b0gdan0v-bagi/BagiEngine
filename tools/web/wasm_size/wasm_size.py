"""What takes the size of a web build's `.wasm`: by section and, under `code`, by namespace, class and function. Standard library only.

    python3 tools/web/wasm_size/wasm_size.py tree <file.wasm> [--symbols FILE] [--depth 3] [--top 15] [--min-bytes N] [--json FILE]
    python3 tools/web/wasm_size/wasm_size.py report <file.wasm | tree.json> --html FILE [--symbols FILE] [--min-bytes N]

`tree` prints the tree to `--depth` levels, at most `--top` children per node (a line says how many are left out), with the bytes, the
share of the parent and the share of the file; `--json` writes the whole tree, not cut by depth (`wasm_tree.Node.to_json`). The names
come from the symbol map beside the file (a Release web link writes `<Game>.html.symbols`) or from `--symbols`, else from the file's
`name` section (`wasm_names.py`). The `.wasm` is only read. Exit 0, or 1 with one line `wasm_size: <reason>`.

`report` writes the tree as one self-contained HTML page (`report.py`): a treemap, an expandable tree and a search. The input is a
`.wasm` (named as for `tree`) or a path that ends in `.json`, a tree saved by `tree --json`; `--min-bytes` folds the small leaves
into one row so that the page of a Debug file stays small. Only FILE is written.
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

import report
import wasm_names
import wasm_tree
from wasm_reader import WasmError, read_module
from wasm_tree import Node

DEFAULT_DEPTH = 3
DEFAULT_TOP = 15
NAME_WIDTH = 110
INDENT = "  "
SAVED_TREE_SUFFIX = ".json"

NO_NAMES_WARNING = (
    "no symbol map and no name section: functions are `func[<index>]`; build a Release web preset again "
    "(the link writes <Game>.html.symbols beside the page)"
)
NO_DEMANGLER_WARNING = "no llvm-cxxfilt or c++filt found (the emsdk of `python3 CI/scripts/setup_emsdk.py` has one): names stay mangled"


def warn(message: str) -> None:
    wasm_names.warn_on_stderr(message)


def load_tree(wasm_path: Path, symbols_path: Path | None) -> Node:
    try:
        data = wasm_path.read_bytes()
    except OSError as error:
        raise WasmError(f"{wasm_path}: {error.strerror or error}") from error
    module = read_module(data)
    if symbols_path is None:
        symbols_path = wasm_names.find_symbol_map(wasm_path)
    symbol_map = wasm_names.read_symbol_map(symbols_path) if symbols_path is not None else {}
    if module.bodies and not symbol_map and not module.function_names:
        warn(NO_NAMES_WARNING)
    names = wasm_names.function_names(module, symbol_map)
    indexes = list(names)
    mangled = [names[index] for index in indexes]
    demangler = wasm_names.find_demangler()
    if demangler is None and any(name.startswith(wasm_names.MANGLED_PREFIX) for name in mangled):
        warn(NO_DEMANGLER_WARNING)
    demangled = wasm_names.demangle(mangled, demangler, warn)
    return wasm_tree.build_tree(module, dict(zip(indexes, demangled)), wasm_path.name)


def load_saved_tree(path: Path) -> Node:
    try:
        document = json.loads(path.read_text(encoding="utf-8"))
    except OSError as error:
        raise WasmError(f"{path}: {error.strerror or error}") from error
    except ValueError as error:
        raise WasmError(f"{path}: not JSON: {error}") from error
    return Node.from_json(document)


def percent(part: int, whole: int) -> float:
    return 100.0 * part / whole if whole else 0.0


def format_tree(root: Node, depth: int, top: int, min_bytes: int) -> list[str]:
    lines = [f"{'bytes':>13} {'of parent':>9} {'of file':>8}  name"]

    def add(node: Node, level: int, parent_total: int) -> None:
        name = node.name if len(node.name) <= NAME_WIDTH else node.name[: NAME_WIDTH - 3] + "..."
        functions = f"  [{node.count:,} functions]" if node.count > 1 else ""
        lines.append(
            f"{node.total:>13,} {percent(node.total, parent_total):>8.1f}% {percent(node.total, root.total):>7.1f}%  "
            f"{INDENT * level}{name}{functions}"
        )
        if level >= depth:
            return
        children = node.sorted_children()
        shown = [child for child in children[:top] if child.total >= min_bytes]
        for child in shown:
            add(child, level + 1, node.total)
        left_out = children[len(shown) :]
        if left_out:
            hidden = sum(child.total for child in left_out)
            lines.append(
                f"{hidden:>13,} {percent(hidden, node.total):>8.1f}% {percent(hidden, root.total):>7.1f}%  "
                f"{INDENT * (level + 1)}... {len(left_out):,} more"
            )

    add(root, 0, root.total)
    return lines


def run_tree(args: argparse.Namespace) -> int:
    tree = load_tree(args.wasm, args.symbols)
    if args.json is not None:
        try:
            args.json.write_text(json.dumps(tree.to_json()), encoding="utf-8")
        except OSError as error:
            raise WasmError(f"{args.json}: {error.strerror or error}") from error
    print("\n".join(format_tree(tree, args.depth, args.top, args.min_bytes)))
    return 0


def run_report(args: argparse.Namespace) -> int:
    if args.input.suffix.lower() == SAVED_TREE_SUFFIX:
        if args.symbols is not None:
            raise WasmError("--symbols names a symbol map of a .wasm; a saved tree has its names already")
        tree = load_saved_tree(args.input)
    else:
        tree = load_tree(args.input, args.symbols)
    page = report.build_report(tree, args.min_bytes)
    size = report.write_page(args.html, page)
    print(f"wrote {args.html} ({size / report.MEGABYTE:.1f} MB) for {tree.name}: {tree.total:,} bytes, {tree.count:,} functions")
    note = report.page_note(page)
    if note is not None:
        print(note)
    return 0


def non_negative(text: str) -> int:
    value = int(text)
    if value < 0:
        raise argparse.ArgumentTypeError("must not be negative")
    return value


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description="What takes the size of a .wasm.")
    commands = parser.add_subparsers(dest="command", required=True)
    tree = commands.add_parser("tree", help="print the tree of sizes: sections, then namespaces, classes and functions")
    tree.add_argument("wasm", type=Path)
    tree.add_argument("--symbols", type=Path, help="the symbol map (default: <name>.html.symbols, .symbols or .js.symbols beside the file)")
    tree.add_argument("--depth", type=non_negative, default=DEFAULT_DEPTH, help="levels below the file (default %(default)s)")
    tree.add_argument("--top", type=non_negative, default=DEFAULT_TOP, help="children shown per node (default %(default)s)")
    tree.add_argument("--min-bytes", type=non_negative, default=0, help="hide the children smaller than this")
    tree.add_argument("--json", type=Path, help="write the whole tree to this file")
    tree.set_defaults(run=run_tree)
    page = commands.add_parser("report", help="write the tree as one HTML page: a treemap, an expandable tree and a search")
    page.add_argument("input", type=Path, help="a .wasm, or a tree saved by `tree --json` (a path that ends in .json)")
    page.add_argument("--html", type=Path, required=True, help="the page to write")
    page.add_argument("--symbols", type=Path, help="the symbol map of a .wasm (default: as for `tree`)")
    page.add_argument("--min-bytes", type=non_negative, default=0, help="fold the leaves smaller than this into one row (default: keep all)")
    page.set_defaults(run=run_report)
    return parser


def main(argv: list[str] | None = None) -> int:
    args = build_parser().parse_args(argv)
    try:
        return args.run(args)
    except WasmError as error:
        print(f"wasm_size: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
