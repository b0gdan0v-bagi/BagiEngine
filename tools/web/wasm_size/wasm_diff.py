"""The difference of two size trees (`wasm_tree.Node`): what grew, shrank, appeared and went away, node by node. Standard library only,
no I/O; the command is `wasm_size.py compare`.

**Matching.** A node of the old tree and one of the new tree are the same when their names on the path from the root are the same
(`wasm_tree.Node` children are unique by name). A function that is renamed, or whose template arguments change, is one `removed` node
and one `added` node; nothing is guessed from sizes or indexes. A node only in the new tree is `added` and its whole subtree is too;
only in the old tree, `removed` likewise; in both, `changed`. `delta` is `new - old`, so at every node it is the sum of the children's
deltas plus the node's own bytes' change, and at the root it is the difference of the two file sizes.

**What is kept.** A node that is in both trees with the same bytes and function count and no changed descendant is left out, so the
diff of two builds is as small as their change. A node with equal bytes whose children moved stays. The root is always there (its name
is the new file's). Children are sorted by `(-abs(delta), name)`.

**Diff format 1,** the JSON of `to_json` (a tree saved by `tree --json` has `format: 1`; a diff has no `format` key, so the reader of a
tree refuses a diff and a page tells them apart by `diffFormat`):

    {"diffFormat": 1, "old": <old file name>, "new": <new file name>, "oldSize": N, "newSize": N, "root": D}
    D = {"name", "old", "new", "delta", "oldCount", "newCount", "status": "added" | "removed" | "changed", "children": [D, ...]}

`old` / `new` are the node's bytes in each tree, 0 where it is absent. The percent of a change is not stored: `change_percent` (here,
for the text) and `formatChange` of `report_layout.js` (the page) are the one rule `delta` over `old`, with `new` for a node that grew
from nothing.

`fold_small_changes` is the `--min-bytes` of the page and the JSON (the small leaves into one); the text drops them instead.
"""

from __future__ import annotations

from dataclasses import dataclass, field

from wasm_tree import Node

DIFF_FORMAT = 1

ADDED = "added"
REMOVED = "removed"
CHANGED = "changed"

NAME_WIDTH = 110
INDENT = "  "
PATH_SEPARATOR = "::"
NEW_WORD = "new"
NO_PERCENT = "-"
REMOVED_PERCENT = "-100%"
ZERO_PERCENT = "0.0%"
TINY_PERCENT = "<0.1%"
# A percent below this rounds to 0.0 at one decimal
TINY_PERCENT_LIMIT = 0.05


@dataclass
class DiffNode:
    """A node of the diff: its bytes and function count on each side (0 where it is absent) and the changed nodes below it."""

    name: str
    old: int = 0
    new: int = 0
    old_count: int = 0
    new_count: int = 0
    status: str = CHANGED
    children: dict[str, DiffNode] = field(default_factory=dict)

    @property
    def delta(self) -> int:
        return self.new - self.old

    def sorted_children(self) -> list[DiffNode]:
        return sorted(self.children.values(), key=lambda child: (-abs(child.delta), child.name))


def _one_sided(node: Node, status: str) -> DiffNode:
    """`node` and everything below it, all of it `added` or all `removed`."""
    added = status == ADDED
    return DiffNode(
        node.name,
        old=0 if added else node.total,
        new=node.total if added else 0,
        old_count=0 if added else node.count,
        new_count=node.count if added else 0,
        status=status,
        children={name: _one_sided(child, status) for name, child in node.children.items()},
    )


def _diff(old: Node, new: Node) -> DiffNode:
    """The diff of two nodes of the same path, whether or not anything changed (the caller prunes)."""
    children: dict[str, DiffNode] = {}
    for name in [*old.children, *(name for name in new.children if name not in old.children)]:
        before = old.children.get(name)
        after = new.children.get(name)
        if before is None:
            child = _one_sided(after, ADDED)
        elif after is None:
            child = _one_sided(before, REMOVED)
        else:
            child = _diff(before, after)
            if _unchanged(child):
                continue
        children[name] = child
    return DiffNode(new.name, old.total, new.total, old.count, new.count, CHANGED, children)


def _unchanged(node: DiffNode) -> bool:
    return not node.children and node.old == node.new and node.old_count == node.new_count


def diff_trees(old: Node, new: Node) -> DiffNode:
    """The diff of the whole trees by the rules of the module's docstring; the root stays even when nothing changed."""
    return _diff(old, new)


def folded_name(count: int) -> str:
    return f"({count} smaller changes)"


def fold_small_changes(node: DiffNode, min_bytes: int) -> DiffNode:
    """A copy in which the children that have no children of their own and whose `abs(delta)` is below `min_bytes` are one leaf
    `(N smaller changes)` holding their sums. A node with children is never folded; the totals do not change; `node` is not changed."""
    copy = DiffNode(node.name, node.old, node.new, node.old_count, node.new_count, node.status)
    folded = DiffNode("", status=CHANGED)
    folded_leaves = 0
    for child in node.sorted_children():
        if not child.children and abs(child.delta) < min_bytes:
            folded.old += child.old
            folded.new += child.new
            folded.old_count += child.old_count
            folded.new_count += child.new_count
            folded_leaves += 1
        else:
            copy.children[child.name] = fold_small_changes(child, min_bytes)
    if folded_leaves:
        folded.name = folded_name(folded_leaves)
        copy.children[folded.name] = folded
    return copy


def to_json(node: DiffNode, old_name: str, new_name: str) -> dict:
    """The document of diff format 1 for the diff rooted at `node` (the whole files)."""
    return {"diffFormat": DIFF_FORMAT, "old": old_name, "new": new_name, "oldSize": node.old, "newSize": node.new, "root": _to_dict(node)}


def _to_dict(node: DiffNode) -> dict:
    return {
        "name": node.name,
        "old": node.old,
        "new": node.new,
        "delta": node.delta,
        "oldCount": node.old_count,
        "newCount": node.new_count,
        "status": node.status,
        "children": [_to_dict(child) for child in node.sorted_children()],
    }


def format_delta(delta: int) -> str:
    return f"{delta:+,}" if delta else "0"


def change_percent(delta: int, old: int) -> str:
    """The change as text: `+12.3%`, `-4.0%`, `+<0.1%` / `-<0.1%` for a tiny one, `0.0%`, `-100%` when everything went, `new` when it
    grew from nothing and `-` for a change of a node that had no bytes and lost some (impossible for sizes, kept for a hand-made tree)."""
    if delta == 0:
        return ZERO_PERCENT
    if old == 0:
        return NEW_WORD if delta > 0 else NO_PERCENT
    if delta == -old:
        return REMOVED_PERCENT
    percent = 100.0 * delta / old
    if abs(percent) < TINY_PERCENT_LIMIT:
        return f"{'+' if delta > 0 else '-'}{TINY_PERCENT}"
    return f"{percent:+.1f}%"


def _line(delta: int, old: int, new: int, name: str) -> str:
    return f"{format_delta(delta):>13} {change_percent(delta, old):>8} {old:>13,} {new:>13,}  {name}"


def _shorten(name: str) -> str:
    return name if len(name) <= NAME_WIDTH else name[: NAME_WIDTH - 3] + "..."


def _leaves(node: DiffNode, path: list[str], found: list[tuple[DiffNode, str]]) -> None:
    for child in node.children.values():
        child_path = [*path, child.name]
        if child.children:
            _leaves(child, child_path, found)
        else:
            found.append((child, PATH_SEPARATOR.join(child_path)))


def format_diff(root: DiffNode, depth: int, top: int, min_bytes: int, leaves: int) -> list[str]:
    """The text of `compare`: a header, the tree of the changes to `depth` levels below the root (at most `top` children per node, a
    line says how many are left out and their summed delta), then the `leaves` biggest changes of single nodes anywhere with their
    path. `min_bytes` drops a change whose `abs(delta)` is below it (a node that has changes below it is kept, its own delta being
    small only because its children grew and shrank); the left-out line counts what was dropped."""
    if not root.children and root.delta == 0 and root.old_count == root.new_count:
        return [f"no difference: {root.name}, {root.new:,} bytes, {root.new_count:,} functions"]
    lines = [
        f"{root.name}: {root.old:,} -> {root.new:,} bytes, {format_delta(root.delta)} ({change_percent(root.delta, root.old)}), "
        f"{root.old_count:,} -> {root.new_count:,} functions",
        f"{'delta':>13} {'percent':>8} {'old':>13} {'new':>13}  name",
    ]

    def keep(node: DiffNode) -> bool:
        return bool(node.children) or abs(node.delta) >= min_bytes

    def add(node: DiffNode, level: int) -> None:
        lines.append(_line(node.delta, node.old, node.new, f"{INDENT * level}{_shorten(node.name)}"))
        if level >= depth:
            return
        children = node.sorted_children()
        shown = [child for child in children[:top] if keep(child)]
        for child in shown:
            add(child, level + 1)
        shown_ids = {id(child) for child in shown}
        left_out = [child for child in children if id(child) not in shown_ids]
        if left_out:
            lines.append(
                _line(
                    sum(child.delta for child in left_out),
                    sum(child.old for child in left_out),
                    sum(child.new for child in left_out),
                    f"{INDENT * (level + 1)}... {len(left_out):,} more",
                )
            )

    add(root, 0)
    found: list[tuple[DiffNode, str]] = []
    _leaves(root, [], found)
    biggest = sorted((item for item in found if abs(item[0].delta) >= min_bytes), key=lambda item: (-abs(item[0].delta), item[1]))
    if leaves > 0 and biggest:
        lines.append("")
        lines.append("biggest single changes:")
        for node, path in biggest[:leaves]:
            lines.append(_line(node.delta, node.old, node.new, _shorten(path)))
    return lines
