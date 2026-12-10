"""report_layout.js: the treemap layout, the number formats, the walks over the size tree and the search, run under node. The file has
no DOM access, so the same text that the page inlines is loaded as a module. The cases skip without node on PATH.

    .venv/bin/python -m pytest tools/web/wasm_size/tests/test_report_layout.py
"""

import json
import shutil
import subprocess
import tempfile
from pathlib import Path

import pytest

LAYOUT_FILE = Path(__file__).resolve().parents[1] / "report_layout.js"
NODE = shutil.which("node")

pytestmark = pytest.mark.skipif(NODE is None, reason="node is not installed")

# Reads {op, args} cases on stdin, answers one result per case on stdout. A node in a result is replaced by its name (a tile) or by
# {name, size} (a match), so the answer is plain JSON; `pathTo` gets the node as a path, because identity does not cross a JSON.
DRIVER = r"""
const layout = require(process.argv[2]);
const input = JSON.parse(require("fs").readFileSync(0, "utf8"));

function plain(tile) {
    return {name: tile.node.name, x: tile.x, y: tile.y, w: tile.w, h: tile.h, depth: tile.depth, children: tile.children.map(plain)};
}

function bigTree(count) {
    const root = {name: "root", size: 0, count: 0, children: []};
    const parents = [root];
    for (let i = 1; i <= count; ++i) {
        const parent = parents[Math.floor((i - 1) / 4)];
        const node = {name: "Name" + i + (i % 1000 === 0 ? "needle" : ""), size: (i * 7919) % 1000 + 1, count: 1, children: []};
        parent.children.push(node);
        parents.push(node);
    }
    return root;
}

const ops = {
    plain: (fn, args) => layout[fn](...args),
    layoutTiles: (args) => {
        const result = layout.layoutTiles(...args);
        return {tiles: result.tiles.map(plain), skipped: result.skipped};
    },
    diffTiles: (args) => {
        const result = layout.layoutTiles(layout.diffView(args[0]), ...args.slice(1));
        return {tiles: result.tiles.map(plain), skipped: result.skipped};
    },
    pathTo: ([root, path]) => layout.pathTo(root, layout.nodeAt(root, path)),
    pathToStranger: ([root]) => layout.pathTo(root, {name: "stranger", size: 1, children: []}),
    nodeAt: ([root, path]) => {
        const node = layout.nodeAt(root, path);
        return node && node.name;
    },
    crumbs: ([root, path]) => {
        const nodes = layout.crumbs(root, path);
        return nodes && nodes.map((node) => node.name);
    },
    leafName: ([name]) => layout.leafName({name}),
    search: ([root, query, limit]) => {
        const result = layout.search(root, query, limit);
        return {total: result.total, matches: result.matches.map((m) => ({name: m.node.name, size: m.node.size, path: m.path}))};
    },
    deepSearch: ([depth, query]) => {
        let chain = {name: "leaf", size: 1, count: 1, children: []};
        for (let i = 0; i < depth; ++i) {
            chain = {name: "n" + i, size: 1, count: 1, children: [chain]};
        }
        const result = layout.search({name: "root", size: 1, count: 1, children: [chain]}, query, 5);
        return {total: result.total, pathLength: result.matches[0].path.length};
    },
    bigSearch: ([count, query, limit]) => {
        const root = bigTree(count);
        const started = Date.now();
        const result = layout.search(root, query, limit);
        return {total: result.total, matches: result.matches.length, ms: Date.now() - started};
    },
};

const out = input.map((item) => (ops[item.op] ? ops[item.op](item.args) : ops.plain(item.op, item.args)));
process.stdout.write(JSON.stringify(out));
"""


def run(*cases):
    """Runs the cases (`(op, args)`) under node, one result each. Plain ops are the functions of `BagiReportLayout` by name."""
    with tempfile.TemporaryDirectory() as folder:
        driver = Path(folder) / "driver.js"
        driver.write_text(DRIVER, encoding="utf-8")
        done = subprocess.run(
            [NODE, str(driver), str(LAYOUT_FILE)],
            input=json.dumps([{"op": op, "args": args} for op, args in cases]),
            capture_output=True,
            text=True,
            timeout=60,
            check=False,
        )
    assert done.returncode == 0, done.stderr
    return json.loads(done.stdout)


def one(op, *args):
    return run((op, list(args)))[0]


def node(name, size=None, children=()):
    """A tree node; a size left out is the sum of the children's."""
    children = list(children)
    if size is None:
        size = sum(child["size"] for child in children)
    return {"name": name, "size": size, "count": 1, "children": children}


def sample_tree():
    return node(
        "file.wasm",
        children=[
            node(
                "code",
                children=[
                    node("eastl", children=[node("vector<int>", children=[node("push_back(int const&)", 300), node("size() const", 50)])]),
                    node("Game", children=[node("Board", children=[node("Update(float)", 700), node("Draw()", 120)]), node("Run()", 40)]),
                ],
            ),
            node("data", 500),
            node("(headers)", 10),
        ],
    )


def lcg(count, seed=7):
    """Sizes that look random and are the same on every run."""
    values = []
    state = seed
    for _ in range(count):
        state = (state * 1103515245 + 12345) % 2147483648
        values.append(1 + state % 1000)
    return values


# ---------------------------------------------------------------------------------------------------------------------------------
# squarify


def assert_tiles_inside(rects, x, y, width, height):
    for rect in rects:
        assert rect["x"] >= x - 1e-9 and rect["y"] >= y - 1e-9
        assert rect["x"] + rect["w"] <= x + width + 1e-9
        assert rect["y"] + rect["h"] <= y + height + 1e-9


def assert_no_overlap(rects):
    for i, a in enumerate(rects):
        for b in rects[i + 1 :]:
            across = min(a["x"] + a["w"], b["x"] + b["w"]) - max(a["x"], b["x"])
            down = min(a["y"] + a["h"], b["y"] + b["h"]) - max(a["y"], b["y"])
            assert across <= 1e-9 or down <= 1e-9, (a, b)


@pytest.mark.parametrize("rect", [(0, 0, 800, 600), (10, 20, 300, 900), (5, 5, 1000, 40)])
def test_squarify_areas_are_proportional_and_fill_the_rectangle(rect):
    x, y, width, height = rect
    sizes = [900, 40, 300, 5, 120]
    rects = one("squarify", sizes, x, y, width, height)
    areas = [r["w"] * r["h"] for r in rects]
    assert sum(areas) == pytest.approx(width * height, rel=1e-9)
    for size, area in zip(sizes, areas):
        assert area == pytest.approx(size / sum(sizes) * width * height, rel=1e-9)
    assert_tiles_inside(rects, x, y, width, height)
    assert_no_overlap(rects)


def test_squarify_many_sizes_never_overlap():
    sizes = lcg(60)
    rects = one("squarify", sizes, 0, 0, 640, 480)
    assert sum(r["w"] * r["h"] for r in rects) == pytest.approx(640 * 480, rel=1e-9)
    assert_tiles_inside(rects, 0, 0, 640, 480)
    assert_no_overlap(rects)


def test_squarify_keeps_the_input_order():
    rects = one("squarify", [1, 100, 10], 0, 0, 100, 100)
    areas = [r["w"] * r["h"] for r in rects]
    assert areas[1] > areas[2] > areas[0]


def test_squarify_zero_sizes_get_empty_rectangles():
    rects = one("squarify", [0, 50, 0, 50], 3, 4, 100, 100)
    assert [(r["w"], r["h"]) for r in (rects[0], rects[2])] == [(0, 0), (0, 0)]
    assert rects[1]["w"] * rects[1]["h"] == pytest.approx(5000)
    assert rects[3]["w"] * rects[3]["h"] == pytest.approx(5000)


def test_squarify_one_size_takes_the_whole_rectangle():
    assert one("squarify", [42], 1, 2, 30, 40) == [{"x": 1, "y": 2, "w": 30, "h": 40}]


@pytest.mark.parametrize(
    "case",
    [([], 0, 0, 100, 100), ([0, 0], 0, 0, 100, 100), ([5, 5], 0, 0, 0, 100), ([5, 5], 0, 0, 100, 0), ([5, 5], 0, 0, -1, 10)],
    ids=["empty", "zero total", "zero width", "zero height", "negative width"],
)
def test_squarify_degenerate_input_gives_empty_rectangles(case):
    rects = one("squarify", *case)
    assert len(rects) == len(case[0])
    for rect in rects:
        assert (rect["w"], rect["h"]) == (0, 0)
        assert all(isinstance(value, (int, float)) for value in rect.values())


def test_squarify_thin_rectangle_stays_valid():
    sizes = [500, 300, 100, 50, 50]
    rects = one("squarify", sizes, 0, 0, 1000, 0.5)
    assert sum(r["w"] * r["h"] for r in rects) == pytest.approx(500, rel=1e-9)
    assert_tiles_inside(rects, 0, 0, 1000, 0.5)
    assert_no_overlap(rects)


# ---------------------------------------------------------------------------------------------------------------------------------
# layoutTiles


def test_layout_tiles_areas_follow_the_sizes_and_the_biggest_comes_first():
    tree = sample_tree()
    result = one("layoutTiles", tree, 800, 600, {"depth": 1})
    tiles = result["tiles"]
    assert [tile["name"] for tile in tiles] == ["code", "data", "(headers)"]
    total = tree["size"]
    assert result["skipped"] == 0
    for tile, child in zip(tiles, sorted(tree["children"], key=lambda c: -c["size"])):
        assert tile["w"] * tile["h"] == pytest.approx(child["size"] / total * 800 * 600, rel=1e-9)
        assert tile["depth"] == 0 and tile["children"] == []


def test_layout_tiles_nests_children_inside_the_header_and_padding():
    options = {"headerHeight": 20, "padding": 3, "minNested": 40, "minArea": 0, "depth": 2}
    tiles = one("layoutTiles", sample_tree(), 800, 600, options)["tiles"]
    code = tiles[0]
    assert [child["name"] for child in code["children"]] == ["Game", "eastl"]
    for child in code["children"]:
        assert child["depth"] == 1
        assert child["x"] >= code["x"] + 3 - 1e-9
        assert child["y"] >= code["y"] + 20 - 1e-9
        assert child["x"] + child["w"] <= code["x"] + code["w"] - 3 + 1e-9
        assert child["y"] + child["h"] <= code["y"] + code["h"] - 3 + 1e-9
        assert child["children"] == []  # depth 2 stops here


def test_layout_tiles_nest_only_in_big_tiles():
    options = {"minNested": 200, "minArea": 0, "depth": 2}
    tiles = one("layoutTiles", sample_tree(), 800, 600, options)["tiles"]
    by_name = {tile["name"]: tile for tile in tiles}
    assert by_name["code"]["children"]  # big
    assert by_name["data"]["children"] == []  # a leaf
    small = one("layoutTiles", sample_tree(), 150, 100, options)["tiles"]
    assert small[0]["children"] == []  # code is under minNested at this size


def test_layout_tiles_depth_one_has_no_nested_tiles():
    tiles = one("layoutTiles", sample_tree(), 800, 600, {"depth": 1, "minArea": 0})["tiles"]
    assert all(tile["children"] == [] for tile in tiles)


def test_layout_tiles_nested_area_keeps_the_nodes_own_bytes_empty():
    # Game holds 1000 bytes, 500 of them in its children: the other half of its tile stays empty
    parent = node("Game", 1000, [node("a", 250), node("b", 250)])
    tree = node("file.wasm", 1000, [parent])
    tiles = one("layoutTiles", tree, 400, 400, {"minArea": 0, "headerHeight": 0, "padding": 0, "minNested": 0})["tiles"]
    inner = tiles[0]["children"]
    assert sum(t["w"] * t["h"] for t in inner) == pytest.approx(400 * 400 / 2, rel=1e-9)


def test_layout_tiles_min_area_counts_skipped():
    tree = node("file.wasm", children=[node("big", 100000), node("tiny1", 1), node("tiny2", 1), node("zero", 0)])
    result = one("layoutTiles", tree, 100, 100, {"minArea": 10, "depth": 1})
    assert [tile["name"] for tile in result["tiles"]] == ["big"]
    assert result["skipped"] == 3


def test_layout_tiles_max_tiles_keeps_the_largest():
    children = [node(f"n{i}", 100 - i) for i in range(10)]
    tree = node("file.wasm", children=children)
    result = one("layoutTiles", tree, 500, 500, {"maxTiles": 4, "minArea": 0, "depth": 1})
    assert [tile["name"] for tile in result["tiles"]] == ["n0", "n1", "n2", "n3"]
    assert result["skipped"] == 6


def test_layout_tiles_max_tiles_counts_nested_and_drops_children_with_their_parent():
    result = one("layoutTiles", sample_tree(), 800, 600, {"maxTiles": 2, "minArea": 0, "minNested": 0})
    names = [tile["name"] for tile in result["tiles"]]
    assert names == ["code", "data"] or names == ["code"]
    count = sum(1 + len(tile["children"]) for tile in result["tiles"])
    assert count <= 2
    assert result["skipped"] > 0


def test_layout_tiles_of_a_leaf_or_empty_rectangle_is_empty():
    assert one("layoutTiles", node("leaf", 5), 100, 100) == {"tiles": [], "skipped": 0}
    assert one("layoutTiles", sample_tree(), 0, 100) == {"tiles": [], "skipped": 3}


# ---------------------------------------------------------------------------------------------------------------------------------
# the formats


@pytest.mark.parametrize(
    "value, text",
    [(0, "0"), (7, "7"), (999, "999"), (1000, "1,000"), (1234567, "1,234,567"), (123456, "123,456"), (-1234, "-1,234"), (12.6, "13")],
)
def test_format_bytes(value, text):
    assert one("formatBytes", value) == text


@pytest.mark.parametrize(
    "part, whole, text",
    [(123, 1000, "12.3%"), (1, 1000, "0.1%"), (1, 10000, "<0.1%"), (0, 1000, "0%"), (5, 0, "-"), (1000, 1000, "100.0%"), (1, 3, "33.3%")],
)
def test_format_share(part, whole, text):
    assert one("formatShare", part, whole) == text


@pytest.mark.parametrize(
    "delta, text", [(0, "0"), (5, "+5"), (-5, "-5"), (1234, "+1,234"), (-1234567, "-1,234,567"), (None, "0"), (12.6, "+13")]
)
def test_format_delta(delta, text):
    assert one("formatDelta", delta) == text


@pytest.mark.parametrize(
    "delta, old, text",
    [
        (123, 1000, "+12.3%"),
        (-40, 1000, "-4.0%"),
        (1, 100000, "+<0.1%"),
        (-1, 100000, "-<0.1%"),
        (0, 1000, "0.0%"),
        (0, 0, "0.0%"),
        (-1000, 1000, "-100%"),
        (50, 0, "new"),
        (-5, 0, "-"),
        (1000, 1000, "+100.0%"),
        (None, 5, "0.0%"),
    ],
)
def test_format_change_follows_the_text_rule_of_wasm_diff(delta, old, text):
    assert one("formatChange", delta, old) == text


# ---------------------------------------------------------------------------------------------------------------------------------
# the diff view


def dnode(name, old, new, children=(), status="changed", old_count=1, new_count=1):
    return {"name": name, "old": old, "new": new, "delta": new - old, "oldCount": old_count, "newCount": new_count, "status": status,
            "children": list(children)}


def sample_diff():
    return dnode(
        "new.wasm",
        1000,
        1090,
        children=[
            dnode("grew", 100, 160),
            dnode("shrank", 200, 120),
            dnode("added", 0, 30, status="added", old_count=0, children=[dnode("leaf", 0, 30, status="added", old_count=0)]),
            dnode("gone", 40, 0, status="removed", new_count=0),
        ],
    )


def names(view):
    return [child["name"] for child in view["children"]]


def test_diff_view_weighs_by_the_size_of_the_change_and_sorts_by_it():
    view = one("diffView", sample_diff())
    assert names(view) == ["shrank", "grew", "gone", "added"]
    assert [child["size"] for child in view["children"]] == [80, 60, 40, 30]
    assert view["size"] == 80 + 60 + 40 + 30
    assert view["count"] == 1
    # The fields of the diff stay, so the page can read delta, old and new from the view
    assert view["children"][1]["delta"] == 60 and view["children"][1]["old"] == 100 and view["children"][1]["status"] == "changed"


def test_diff_view_keeps_a_whole_added_subtree_and_takes_the_bigger_count():
    view = one("diffView", sample_diff())
    added = view["children"][3]
    assert added["status"] == "added" and added["size"] == 30
    assert [(child["name"], child["size"], child["count"]) for child in added["children"]] == [("leaf", 30, 1)]
    removed = view["children"][2]
    assert removed["count"] == 1 and removed["children"] == []


def test_diff_view_of_children_that_grew_and_shrank_keeps_their_tiles():
    root = dnode("r", 100, 100, children=[dnode("up", 10, 60), dnode("down", 60, 10)])
    view = one("diffView", root)
    # The node's own net change is 0, the weight of its children is 100
    assert view["size"] == 100
    assert [child["size"] for child in view["children"]] == [50, 50]


def test_diff_view_of_a_node_with_a_bigger_own_change_than_its_children_keeps_the_difference_empty():
    root = dnode("r", 0, 500, children=[dnode("a", 0, 100)])
    assert one("diffView", root)["size"] == 500


def test_diff_view_tolerates_a_missing_children_list():
    view = one("diffView", {"name": "x", "old": 1, "new": 3, "delta": 2, "oldCount": 1, "newCount": 2, "status": "changed"})
    assert view["children"] == [] and view["size"] == 2 and view["count"] == 2


def test_diff_view_does_not_change_its_input():
    root = sample_diff()
    one("diffView", root)
    assert [child["name"] for child in root["children"]] == ["grew", "shrank", "added", "gone"]
    assert "size" not in root


def test_diff_tiles_do_not_overlap_stay_inside_and_follow_the_weights():
    result = one("diffTiles", sample_diff(), 800, 600, {"depth": 1})
    tiles = result["tiles"]
    assert sorted(tile["name"] for tile in tiles) == ["added", "gone", "grew", "shrank"]
    assert_no_overlap(tiles)
    assert_tiles_inside(tiles, 0, 0, 800, 600)
    area = {tile["name"]: tile["w"] * tile["h"] for tile in tiles}
    total = 800 * 600
    assert area["shrank"] == pytest.approx(total * 80 / 210)
    assert area["grew"] == pytest.approx(total * 60 / 210)
    assert area["gone"] == pytest.approx(total * 40 / 210)
    assert area["added"] == pytest.approx(total * 30 / 210)


def test_the_layout_functions_walk_a_diff_view():
    view = sample_diff()
    assert one("search", one("diffView", view), "leaf", 5)["matches"][0]["path"] == ["added", "leaf"]


# ---------------------------------------------------------------------------------------------------------------------------------
# paths


def test_node_at_path_to_crumbs_round_trip():
    tree = sample_tree()
    paths = [[], ["code"], ["code", "Game"], ["code", "Game", "Board", "Draw()"], ["data"]]
    for path in paths:
        name = path[-1] if path else "file.wasm"
        assert one("nodeAt", tree, path) == name
        assert one("pathTo", tree, path) == path
        assert one("crumbs", tree, path) == ["file.wasm"] + path


def test_missing_paths_give_null():
    tree = sample_tree()
    assert one("nodeAt", tree, ["code", "nope"]) is None
    assert one("nodeAt", tree, ["data", "deeper"]) is None
    assert one("crumbs", tree, ["code", "nope"]) is None
    assert one("pathToStranger", tree) is None


def test_leaf_name_cuts_the_parameters_and_the_template_arguments():
    assert one("leafName", "push_back(int const&)") == "push_back"
    assert one("leafName", "vector<int, eastl::allocator<int>>") == "vector"
    assert one("leafName", "(C and runtime)") == "(C and runtime)"
    assert one("leafName", "operator<<(A&, int)") == "operator<<(A&, int)"
    assert one("leafName", "code") == "code"


# ---------------------------------------------------------------------------------------------------------------------------------
# search


def test_search_is_case_insensitive_and_runs_over_the_path():
    tree = sample_tree()
    result = one("search", tree, "BOARD update", 10)
    assert result["total"] == 1
    assert result["matches"] == [{"name": "Update(float)", "size": 700, "path": ["code", "Game", "Board", "Update(float)"]}]


def test_search_matches_a_node_below_a_matched_node_too():
    result = one("search", sample_tree(), "eastl", 10)
    assert result["total"] == 4  # eastl, vector<int>, push_back, size
    assert [m["name"] for m in result["matches"]] == ["eastl", "vector<int>", "push_back(int const&)", "size() const"]


def test_search_takes_a_path_with_the_separator():
    result = one("search", sample_tree(), "eastl::vector", 10)
    assert [m["name"] for m in result["matches"]] == ["vector<int>", "push_back(int const&)", "size() const"]


def test_search_does_not_see_the_name_of_the_root():
    assert one("search", sample_tree(), "wasm", 10) == {"matches": [], "total": 0}


def test_search_orders_by_size_then_path_and_limit_cuts_matches_only():
    result = one("search", node("r", children=[node("xb", 5), node("xa", 5), node("xc", 9), node("xd", 1)]), "x", 2)
    assert [m["name"] for m in result["matches"]] == ["xc", "xa"]
    assert result["total"] == 4


@pytest.mark.parametrize("query", ["", "   ", "\t"])
def test_search_empty_query_matches_nothing(query):
    result = one("search", sample_tree(), query, 10)
    assert result["total"] == 0 and result["matches"] == []


def test_search_in_a_tree_of_a_hundred_thousand_nodes_is_quick():
    result = one("bigSearch", 100000, "needle", 200)
    # The 100 named nodes and everything below them (their path holds the word too); the list is cut at the limit
    assert result["total"] > 100
    assert result["matches"] == 200
    assert result["ms"] < 3000


def test_search_deep_path_does_not_recurse():
    assert one("deepSearch", 20000, "leaf") == {"total": 1, "pathLength": 20001}
