"""wasm_diff.py: the diff of two hand-made trees, its fold, its JSON and its text."""

import json

import pytest

import wasm_diff
from wasm_diff import ADDED, CHANGED, REMOVED, DiffNode
from wasm_tree import Node


def tree(*entries, name="Game.wasm"):
    """A tree from `(path, bytes)` pairs, one function each."""
    root = Node(name)
    for path, size in entries:
        root.add(list(path), size, functions=1)
    return root


def walk(node, path=()):
    yield path, node
    for child in node.children.values():
        yield from walk(child, (*path, child.name))


def child(node, *path):
    for name in path:
        node = node.children[name]
    return node


OLD = tree((("code", "ns", "grow"), 100), (("code", "ns", "same"), 50), (("code", "ns", "shrink"), 80), (("code", "ns", "gone"), 30), (("data",), 10))
NEW = tree((("code", "ns", "grow"), 160), (("code", "ns", "same"), 50), (("code", "ns", "shrink"), 60), (("code", "ns", "fresh"), 40), (("data",), 10))


def test_added_removed_and_changed_nodes_have_their_status_and_sides():
    diff = wasm_diff.diff_trees(OLD, NEW)
    ns = child(diff, "code", "ns")
    assert (ns.status, ns.old, ns.new, ns.delta) == (CHANGED, 260, 310, 50)
    grow = ns.children["grow"]
    assert (grow.status, grow.old, grow.new, grow.delta, grow.old_count, grow.new_count) == (CHANGED, 100, 160, 60, 1, 1)
    fresh = ns.children["fresh"]
    assert (fresh.status, fresh.old, fresh.new, fresh.old_count, fresh.new_count) == (ADDED, 0, 40, 0, 1)
    gone = ns.children["gone"]
    assert (gone.status, gone.old, gone.new, gone.old_count, gone.new_count) == (REMOVED, 30, 0, 1, 0)
    assert ns.children["shrink"].delta == -20
    assert diff.name == "Game.wasm" and diff.status == CHANGED


def test_unchanged_nodes_are_left_out_but_the_root_stays():
    diff = wasm_diff.diff_trees(OLD, NEW)
    assert "same" not in child(diff, "code", "ns").children
    assert "data" not in diff.children
    same = wasm_diff.diff_trees(OLD, OLD)
    assert same.children == {} and same.delta == 0 and same.old == OLD.total


def test_an_added_subtree_is_added_whole_and_a_removed_one_removed_whole():
    old = tree((("code", "a", "x"), 10))
    new = tree((("code", "a", "x"), 10), (("code", "b", "c", "f"), 7), (("code", "b", "c", "g"), 5))
    diff = wasm_diff.diff_trees(old, new)
    b = child(diff, "code", "b")
    assert {node.status for _, node in walk(b)} == {ADDED}
    assert (b.new, b.new_count, child(b, "c", "f").new) == (12, 2, 7)
    back = wasm_diff.diff_trees(new, old)
    assert {node.status for _, node in walk(child(back, "code", "b"))} == {REMOVED}
    assert child(back, "code", "b").delta == -12


def test_a_node_with_equal_bytes_whose_children_moved_stays():
    old = tree((("code", "ns", "f"), 10), (("code", "ns", "g"), 20))
    new = tree((("code", "ns", "f"), 20), (("code", "ns", "g"), 10))
    diff = wasm_diff.diff_trees(old, new)
    ns = child(diff, "code", "ns")
    assert ns.delta == 0 and ns.status == CHANGED
    assert (ns.children["f"].delta, ns.children["g"].delta) == (10, -10)


def test_a_node_with_the_same_bytes_but_another_function_count_stays():
    old = tree((("code", "f"), 10))
    new = Node("Game.wasm")
    new.add(["code", "f"], 5, functions=1)
    new.add(["code", "f"], 5, functions=1)
    diff = wasm_diff.diff_trees(old, new)
    assert child(diff, "code", "f").new_count == 2


def test_deltas_add_up_at_every_node():
    diff = wasm_diff.diff_trees(OLD, NEW)
    assert diff.delta == NEW.total - OLD.total
    for _, node in walk(diff):
        if node.children:
            # The own bytes of a node of these trees are 0, so the children carry the whole change
            assert node.delta == sum(kid.delta for kid in node.children.values())
    own = Node("f.wasm")
    own.add(["code"], 5, functions=0)
    own.add(["code", "x"], 3, functions=1)
    other = Node("f.wasm")
    other.add(["code"], 9, functions=0)
    other.add(["code", "x"], 3, functions=1)
    code = child(wasm_diff.diff_trees(own, other), "code")
    assert code.delta == 4 and sum(kid.delta for kid in code.children.values()) == 0


def test_children_are_sorted_by_absolute_delta_then_name():
    old = tree((("a",), 10), (("b",), 10), (("c",), 10), (("d",), 10))
    new = tree((("a",), 15), (("b",), 5), (("c",), 30), (("d",), 15))
    diff = wasm_diff.diff_trees(old, new)
    assert [kid.name for kid in diff.sorted_children()] == ["c", "a", "b", "d"]
    document = wasm_diff.to_json(diff, "o", "n")
    assert [kid["name"] for kid in document["root"]["children"]] == ["c", "a", "b", "d"]


def test_hostile_names_stay_as_they_are():
    name = '</script><!-- "q"   é <T<int>>'
    diff = wasm_diff.diff_trees(tree(), tree((("code", name), 4)))
    assert name in diff.children["code"].children
    document = wasm_diff.to_json(diff, name + ".old", name + ".new")
    assert document["root"]["children"][0]["children"][0]["name"] == name
    assert document["old"] == name + ".old"
    assert any(line.endswith(name) for line in wasm_diff.format_diff(diff, 3, 15, 0, 10))


def test_fold_never_folds_a_node_with_children_and_keeps_every_sum():
    old = tree((("code", "ns", "a"), 10), (("code", "ns", "b"), 10), (("code", "ns", "c"), 100), (("code", "z"), 5))
    new = tree((("code", "ns", "a"), 12), (("code", "ns", "b"), 7), (("code", "ns", "c"), 300), (("code", "z"), 6))
    diff = wasm_diff.diff_trees(old, new)
    folded = wasm_diff.fold_small_changes(diff, 50)
    code = folded.children["code"]
    # `z` (delta 1) is a leaf under `code` and folds; `ns` has children and stays whatever its delta
    assert sorted(code.children) == ["(1 smaller changes)", "ns"]
    assert sorted(code.children["ns"].children) == ["(2 smaller changes)", "c"]
    assert folded.delta == diff.delta and (folded.old, folded.new) == (diff.old, diff.new)
    for _, node in walk(folded):
        if node.children:
            assert node.delta == sum(kid.delta for kid in node.children.values())


def test_fold_sums_leaves_and_leaves_the_input_alone():
    old = tree((("a",), 10), (("b",), 10), (("c",), 100))
    new = tree((("a",), 12), (("b",), 7), (("c",), 300))
    diff = wasm_diff.diff_trees(old, new)
    before = wasm_diff.to_json(diff, "o", "n")
    folded = wasm_diff.fold_small_changes(diff, 50)
    assert wasm_diff.to_json(diff, "o", "n") == before
    small = folded.children["(2 smaller changes)"]
    assert (small.old, small.new, small.old_count, small.new_count, small.delta, small.status) == (20, 19, 2, 2, -1, CHANGED)
    assert wasm_diff.fold_small_changes(diff, 0).children.keys() == diff.children.keys()


def test_the_json_is_diff_format_1():
    diff = wasm_diff.diff_trees(OLD, NEW)
    document = wasm_diff.to_json(diff, "old.wasm", "new.wasm")
    assert json.loads(json.dumps(document)) == document
    assert "format" not in document
    assert (document["diffFormat"], document["old"], document["new"]) == (1, "old.wasm", "new.wasm")
    assert (document["oldSize"], document["newSize"]) == (OLD.total, NEW.total)
    root = document["root"]
    assert set(root) == {"name", "old", "new", "delta", "oldCount", "newCount", "status", "children"}
    assert root["delta"] == NEW.total - OLD.total
    fresh = root["children"][0]["children"][0]["children"]
    assert {"name": "fresh", "old": 0, "new": 40, "delta": 40, "oldCount": 0, "newCount": 1, "status": "added", "children": []} in fresh


def test_a_diff_is_not_a_tree_for_the_reader_of_trees():
    document = wasm_diff.to_json(wasm_diff.diff_trees(OLD, NEW), "o", "n")
    with pytest.raises(Exception, match="not a wasm_size tree"):
        Node.from_json(document)


@pytest.mark.parametrize(
    ("delta", "old", "text"),
    [
        (123, 1000, "+12.3%"),
        (-40, 1000, "-4.0%"),
        (0, 1000, "0.0%"),
        (0, 0, "0.0%"),
        (40, 0, "new"),
        (-30, 30, "-100%"),
        (1, 100000, "+<0.1%"),
        (-1, 100000, "-<0.1%"),
        (-5, 0, "-"),
    ],
)
def test_the_percent_forms(delta, old, text):
    assert wasm_diff.change_percent(delta, old) == text


def test_the_delta_has_a_sign_and_separators():
    assert wasm_diff.format_delta(1234567) == "+1,234,567"
    assert wasm_diff.format_delta(-1234) == "-1,234"
    assert wasm_diff.format_delta(0) == "0"


def test_the_text_has_a_header_the_changes_and_the_biggest_leaves():
    lines = wasm_diff.format_diff(wasm_diff.diff_trees(OLD, NEW), 3, 15, 0, 10)
    assert lines[0] == "Game.wasm: 270 -> 320 bytes, +50 (+18.5%), 5 -> 5 functions"
    assert lines[1].split() == ["delta", "percent", "old", "new", "name"]
    assert lines[2].split() == ["+50", "+18.5%", "270", "320", "Game.wasm"]
    # One indent step (two spaces) per level: the file, `code`, `ns`, then the functions
    assert lines[3].endswith("  code") and lines[4].endswith("    ns") and lines[5].endswith("      grow")
    tail = lines[lines.index("biggest single changes:") + 1 :]
    assert [line.split()[-1] for line in tail] == ["code::ns::grow", "code::ns::fresh", "code::ns::gone", "code::ns::shrink"]
    assert next(line for line in tail if line.endswith("fresh")).split()[:2] == ["+40", "new"]
    assert next(line for line in tail if line.endswith("gone")).split()[:2] == ["-30", "-100%"]


def test_top_and_depth_cut_the_tree_and_a_line_says_what_is_left_out():
    old = tree(*(((f"n{i}",), 10) for i in range(5)))
    new = tree(*(((f"n{i}",), 10 + i + 1) for i in range(5)))
    lines = wasm_diff.format_diff(wasm_diff.diff_trees(old, new), 3, 2, 0, 0)
    assert lines[-1].endswith("... 3 more")
    assert lines[-1].split()[0] == "+6" and lines[-1].split()[1] == "+20.0%"
    shallow = wasm_diff.format_diff(wasm_diff.diff_trees(old, new), 0, 2, 0, 0)
    assert len(shallow) == 3 and shallow[-1].split()[-1] != "more"


def test_min_bytes_drops_small_changes_from_the_text_and_counts_them():
    old = tree((("big",), 1000), (("small",), 10), (("tiny",), 10))
    new = tree((("big",), 2000), (("small",), 14), (("tiny",), 12))
    lines = wasm_diff.format_diff(wasm_diff.diff_trees(old, new), 3, 15, 100, 10)
    text = "\n".join(lines)
    assert "small" not in text.replace("... 2 more", "") and "tiny" not in text
    assert lines[-1].startswith("biggest") is False
    more = next(line for line in lines if line.endswith("... 2 more"))
    assert more.split()[0] == "+6"


def test_a_node_with_changes_below_survives_min_bytes_though_its_delta_is_small():
    old = tree((("ns", "f"), 1000), (("ns", "g"), 1000))
    new = tree((("ns", "f"), 1500), (("ns", "g"), 500))
    lines = wasm_diff.format_diff(wasm_diff.diff_trees(old, new), 3, 15, 100, 0)
    assert any(line.endswith("ns") for line in lines)
    assert any(line.endswith("f") for line in lines)


def test_no_difference_is_one_line():
    lines = wasm_diff.format_diff(wasm_diff.diff_trees(OLD, OLD), 3, 15, 0, 10)
    assert lines == [f"no difference: Game.wasm, {OLD.total:,} bytes, {OLD.count:,} functions"]


def test_leaves_zero_prints_no_leaf_section():
    lines = wasm_diff.format_diff(wasm_diff.diff_trees(OLD, NEW), 3, 15, 0, 0)
    assert "biggest single changes:" not in lines
    limited = wasm_diff.format_diff(wasm_diff.diff_trees(OLD, NEW), 3, 15, 0, 2)
    assert len(limited[limited.index("biggest single changes:") + 1 :]) == 2


def test_a_diff_node_is_a_plain_dataclass():
    node = DiffNode("x", old=3, new=5)
    assert node.delta == 2 and node.status == CHANGED and node.children == {}
