"""report_page.js: the DOM script of the size report, syntax-checked and, with node, run to the end in a fake `document` that records
what it makes. The script is cut out of a page that `report.build_report` made, so the text under test is what a browser gets. What
the fake cannot say (the look, real clicks, the layout of the page) is the browser smoke.

    .venv/bin/python -m pytest tools/web/wasm_size/tests/test_report_page.py

The cases skip without node on PATH.
"""

import json
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

import pytest

import report
import wasm_diff
import wasm_size
from conftest import BODIES, write_game
from page_fixtures import read_page, sample_tree
from wasm_tree import Node

PAGE_FILE = Path(__file__).resolve().parents[1] / "report_page.js"
ENGINE_ROOT = Path(__file__).resolve().parents[4]
SETUP_VENV = ENGINE_ROOT / "CI" / "scripts" / "setup_web_venv.py"
SMOKE = Path(__file__).resolve().parent / "report_smoke.py"
NODE = shutil.which("node")

needs_node = pytest.mark.skipif(NODE is None, reason="node is not installed")

# Reads {layout, page, data} on stdin, runs both scripts in a context whose `document` and `window` are fakes, then runs the case
# named by argv[2] (the clicks and the typing of a user) and prints the observations as JSON.
DRIVER = r"""
const vm = require("vm");
const input = JSON.parse(require("fs").readFileSync(0, "utf8"));

class Fake {
    constructor(tag) {
        this.tagName = String(tag).toUpperCase();
        this.children = [];
        this.parent = null;
        this.className = "";
        this.style = {};
        this.listeners = {};
        this.title = "";
        this.hidden = false;
        this.value = "";
        this.clientWidth = 800;
        this.clientHeight = 600;
        this.scrolled = 0;
        this._text = "";
    }
    get isFragment() { return this.tagName === "#FRAGMENT"; }
    set textContent(text) {
        for (const child of this.children) { child.parent = null; }
        this.children = [];
        this._text = String(text);
    }
    get textContent() { return this._text + this.children.map((child) => child.textContent).join(""); }
    appendChild(child) {
        if (child.isFragment) {
            for (const kid of child.children.splice(0)) { this.appendChild(kid); }
            return child;
        }
        if (child.parent) { child.parent.children.splice(child.parent.children.indexOf(child), 1); }
        child.parent = this;
        this.children.push(child);
        return child;
    }
    addEventListener(type, handler) { (this.listeners[type] = this.listeners[type] || []).push(handler); }
    fire(type, event) {
        const made = Object.assign({target: this, key: "", preventDefault() {}, stopPropagation() {}}, event || {});
        for (const handler of this.listeners[type] || []) { handler(made); }
    }
    scrollIntoView() { ++this.scrolled; }
    focus() {}
    get classes() { return this.className.split(" "); }
    find(predicate, found) {
        found = found || [];
        if (predicate(this)) { found.push(this); }
        for (const child of this.children) { child.find(predicate, found); }
        return found;
    }
    withClass(name) { return this.find((node) => node.classes.includes(name)); }
}

const ids = {};
const frames = [];
const timers = [];
const documentFake = new Fake("document");
documentFake.getElementById = (id) => (ids[id] = ids[id] || new Fake("div"));
documentFake.createElement = (tag) => new Fake(tag);
documentFake.createDocumentFragment = () => new Fake("#fragment");
for (const id of ["search-results", "breadcrumb", "treemap", "tree", "status", "file-name", "totals"]) { ids[id] = new Fake("div"); }
ids["report-data"] = new Fake("script");
ids["report-data"]._text = input.data;
ids.search = new Fake("input");
const windowFake = new Fake("window");
windowFake.requestAnimationFrame = (callback) => frames.push(callback);
const sandbox = vm.createContext({
    document: documentFake, window: windowFake,
    setTimeout: (callback, delay) => { timers.push({callback, delay, live: true}); return timers.length; },
    clearTimeout: (id) => { if (timers[id - 1]) { timers[id - 1].live = false; } },
});
function runFrames() { while (frames.length > 0) { frames.shift()(); } }
function runTimers() { for (const timer of timers) { if (timer.live) { timer.live = false; timer.callback(); } } }
const run = {error: null};
try {
    vm.runInContext(input.layout, sandbox);
    vm.runInContext(input.page, sandbox);
} catch (error) {
    run.error = String(error && error.stack || error);
}
const world = {ids, frames, timers, documentFake, windowFake, runFrames, runTimers, Fake, run};
const outcome = require(process.argv[2])(world, input);
console.log(JSON.stringify(outcome === undefined ? {run: run} : Object.assign({run: run}, outcome)));
"""

SCENARIOS = {
    "plain": r"""
module.exports = (world) => {
    const tiles = world.ids.treemap.withClass("tile");
    return {
        tiles: tiles.length,
        titles: tiles.map((tile) => tile.title),
        labels: world.ids.treemap.withClass("label").map((label) => label.textContent),
        status: world.ids.status.textContent,
        totals: world.ids.totals.textContent,
        fileName: world.ids["file-name"].textContent,
        crumbs: world.ids.breadcrumb.children.map((child) => child.tagName + ":" + child.textContent),
        listeners: Object.keys(world.documentFake.listeners).concat(Object.keys(world.windowFake.listeners)),
        timers: world.timers.length,
    };
};
""",
    "zoom": r"""
module.exports = (world) => {
    const zoomable = world.ids.treemap.withClass("has-children");
    const before = world.ids.treemap.withClass("tile").length;
    zoomable[0].fire("click");
    const afterZoom = world.ids.breadcrumb.children.map((child) => child.tagName + ":" + child.textContent);
    const status = world.ids.status.textContent;
    const crumbButtons = world.ids.breadcrumb.children.filter((child) => child.tagName === "BUTTON");
    crumbButtons[0].fire("click");
    return {
        before, afterZoom, status,
        back: world.ids.breadcrumb.children.map((child) => child.tagName),
        selected: world.ids.treemap.withClass("selected").length,
    };
};
""",
    "keys": r"""
module.exports = (world) => {
    const crumbs = () => world.ids.breadcrumb.children.filter((child) => child.tagName === "BUTTON").length;
    world.ids.treemap.withClass("has-children")[0].fire("click");
    const zoomed = crumbs();
    world.documentFake.fire("keydown", {key: "Backspace", target: world.ids.search});
    const typing = crumbs();
    world.documentFake.fire("keydown", {key: "Escape", target: world.documentFake});
    return {zoomed, typing, up: crumbs()};
};
""",
    "leafclick": r"""
module.exports = (world) => {
    const leaves = world.ids.treemap.withClass("tile").filter((tile) => !tile.classes.includes("has-children"));
    leaves[0].fire("click");
    return {status: world.ids.status.textContent, selected: world.ids.treemap.withClass("selected").length,
            crumbs: world.ids.breadcrumb.children.filter((child) => child.tagName === "BUTTON").length};
};
""",
    "resize": r"""
module.exports = (world) => {
    const before = world.ids.treemap.withClass("tile").length;
    world.windowFake.fire("resize");
    world.windowFake.fire("resize");
    world.windowFake.fire("resize");
    const queued = world.frames.length;
    world.ids.treemap.clientWidth = 200;
    world.ids.treemap.clientHeight = 100;
    world.runFrames();
    const widest = Math.max(...world.ids.treemap.withClass("tile").map((tile) => parseFloat(tile.style.left) + parseFloat(tile.style.width)));
    return {before, queued, widest};
};
""",
    "wide": r"""
module.exports = (world) => {
    const rows = () => world.ids.tree.withClass("row");
    const rowOf = (name) => rows().find((row) => row.children[2].textContent === name);
    const toggle = (name) => rowOf(name).children[1].fire("click");
    const names = () => rows().map((row) => row.children[2].textContent);
    const atStart = names();
    toggle("code");
    toggle("wide");
    const opened = rows().length;
    const wideRows = rows().filter((row) => row.children[2].textContent.startsWith("leaf")).length;
    const more = world.ids.tree.withClass("more");
    const moreText = more.length === 1 ? more[0].textContent : null;
    more[0].fire("click");
    const afterMore = rows().filter((row) => row.children[2].textContent.startsWith("leaf")).length;
    toggle("wide");
    const hiddenBox = rowOf("wide").parent.withClass("children")[0].hidden;
    toggle("wide");
    const reopened = rows().length;
    rowOf("wide").children[2].fire("click");
    return {atStart, opened, wideRows, moreText, afterMore, hiddenBox, reopened,
            crumbs: world.ids.breadcrumb.children.map((child) => child.textContent),
            selectedRows: world.ids.tree.withClass("selected").map((row) => row.children[2].textContent),
            bar: rowOf("data").children[0].style.width};
};
""",
    "search": r"""
module.exports = (world) => {
    const box = world.ids.search;
    const live = () => world.timers.filter((timer) => timer.live).length;
    const out = {timersBefore: world.timers.length, resultsHiddenAtStart: world.ids["search-results"].hidden === false ? false : true};
    box.value = "leaf5";
    box.fire("input");
    box.value = "leaf50";
    box.fire("input");
    out.live = live();
    out.delays = world.timers.map((timer) => timer.delay);
    world.runTimers();
    const results = world.ids["search-results"];
    out.hidden = results.hidden;
    out.summary = results.withClass("summary")[0].textContent;
    out.results = results.withClass("result").map((row) => row.children[0].textContent);
    results.withClass("result")[0].fire("click");
    out.status = world.ids.status.textContent;
    out.hiddenAfterClick = results.hidden;
    out.selectedRows = world.ids.tree.withClass("selected").map((row) => row.children[2].textContent);
    out.scrolled = world.ids.tree.withClass("selected").map((row) => row.scrolled);
    out.crumbs = world.ids.breadcrumb.children.map((child) => child.textContent);
    box.value = "";
    box.fire("input");
    out.liveAfterEmpty = live();
    out.hiddenWhenEmpty = results.hidden;
    box.value = "zzzzz";
    box.fire("input");
    world.runTimers();
    out.none = results.withClass("summary")[0].textContent;
    box.fire("keydown", {key: "Escape"});
    out.afterEscape = {value: box.value, hidden: results.hidden};
    return out;
};
""",
    "diff": r"""
module.exports = (world) => {
    const texts = (node, name) => node.withClass(name).map((item) => item.textContent);
    const tiles = () => world.ids.treemap.withClass("tile").map((tile) => ({
        label: tile.withClass("label").map((label) => label.textContent)[0] || null,
        classes: tile.classes.filter((name) => name !== "tile"), background: tile.style.background || null, title: tile.title}));
    const rows = () => world.ids.tree.withClass("row").map((row) => ({
        name: row.children[2].textContent, tags: texts(row, "tag"), cells: texts(row, "num")}));
    const out = {tiles: tiles(), rows: rows(), totals: world.ids.totals.textContent, fileName: world.ids["file-name"].textContent,
                 status: world.ids.status.textContent, bar: world.ids.tree.withClass("bar")[1].style.width};
    const added = world.ids.treemap.withClass("tile").find((tile) => tile.withClass("label")[0].textContent.startsWith("Added"));
    added.fire("click");
    out.statusAdded = world.ids.status.textContent;
    out.rowsAfter = rows();
    const box = world.ids.search;
    box.value = "grow";
    box.fire("input");
    world.runTimers();
    out.results = world.ids["search-results"].withClass("result").map((row) => ({name: row.children[0].textContent,
                                                                                  cells: texts(row, "num")}));
    world.ids["search-results"].withClass("result")[0].fire("click");
    out.statusSearch = world.ids.status.textContent;
    out.crumbs = world.ids.breadcrumb.children.map((child) => child.textContent);
    return out;
};
""",
}


def page_scripts(tree: Node, min_bytes: int = 0):
    """The text of the three scripts of a built page: the data JSON, the layout and the page script."""
    scripts = read_page(report.build_report(tree, min_bytes)).scripts
    return scripts[0][1], scripts[1][1], scripts[2][1]


def run_scenario(name: str, data: str, layout: str, page: str):
    with tempfile.TemporaryDirectory() as folder:
        driver = Path(folder) / "driver.js"
        driver.write_text(DRIVER, encoding="utf-8")
        scenario = Path(folder) / "scenario.js"
        scenario.write_text(SCENARIOS[name], encoding="utf-8")
        done = subprocess.run([NODE, str(driver), str(scenario)], input=json.dumps({"data": data, "layout": layout, "page": page}),
                              capture_output=True, text=True, timeout=60)
    assert done.returncode == 0, done.stderr
    return json.loads(done.stdout)


def old_and_new_trees():
    old = Node("old.wasm")
    old.add(["code", "ns", "Grow"], 100, 1)
    old.add(["code", "ns", "Shrink"], 200, 2)
    old.add(["code", "Removed"], 40, 1)
    old.add(["data"], 500)
    new = Node("new.wasm")
    new.add(["code", "ns", "Grow"], 160, 1)
    new.add(["code", "ns", "Shrink"], 120, 2)
    new.add(["code", "Added"], 30, 1)
    new.add(["data"], 520)
    return old, new


def diff_document():
    old, new = old_and_new_trees()
    return wasm_diff.to_json(wasm_diff.diff_trees(old, new), "old.wasm", "new.wasm")


def run_on_diff(name: str, document=None):
    _, layout, page = page_scripts(sample_tree())
    return run_scenario(name, json.dumps(document or diff_document()), layout, page)


def run_on(tree: Node, name: str, min_bytes: int = 0):
    data, layout, page = page_scripts(tree, min_bytes)
    return run_scenario(name, data, layout, page)


def test_the_page_script_is_valid_javascript():
    if NODE is None:
        pytest.skip("node is not installed")
    done = subprocess.run([NODE, "--check", str(PAGE_FILE)], capture_output=True, text=True)
    assert done.returncode == 0, done.stderr


def test_the_page_script_never_puts_a_name_into_html():
    # A name is data: the script may only use textContent and properties
    source = PAGE_FILE.read_text(encoding="utf-8")
    for forbidden in ("innerHTML", "outerHTML", "insertAdjacentHTML", "document.write", "eval(", "new Function"):
        assert forbidden not in source


@needs_node
def test_the_page_script_draws_the_root_to_the_end():
    result = run_on(sample_tree(), "plain")
    assert result["run"]["error"] is None
    assert result["tiles"] >= 3
    assert result["fileName"] == "game.wasm"
    assert "bytes" in result["totals"] and "functions" in result["totals"]
    assert result["crumbs"] == ["SPAN:game.wasm"]
    assert "bytes" in result["status"] and "of the file" in result["status"]
    # Every tile has a tooltip with the full name, bytes, shares and the function count, and a label with the share
    assert all("bytes" in title and "of the file" in title and "functions" in title for title in result["titles"])
    assert any(label.startswith("data ") and label.endswith("%") for label in result["labels"])
    # The only timer of the page is the search's, so nothing runs while nothing happens
    assert result["timers"] == 0
    assert {"keydown", "resize"} <= set(result["listeners"])


@needs_node
def test_a_format_2_document_gives_a_message_and_no_exception():
    tree = sample_tree()
    data, layout, page = page_scripts(tree)
    document = json.loads(data)
    document["format"] = 2
    result = run_scenario("plain", json.dumps(document), layout, page)
    assert result["run"]["error"] is None
    assert "format 2" in result["status"]
    assert result["tiles"] == 0


@needs_node
def test_a_document_that_is_not_json_gives_a_message_and_no_exception():
    _, layout, page = page_scripts(sample_tree())
    result = run_scenario("plain", "not json", layout, page)
    assert result["run"]["error"] is None
    assert "cannot be read" in result["status"]


@needs_node
def test_a_click_on_a_tile_with_children_zooms_and_the_breadcrumb_returns():
    result = run_on(sample_tree(), "zoom")
    assert result["run"]["error"] is None
    assert result["before"] > 0
    # Two crumbs after the zoom: the root as a button, the node as the plain current one
    assert result["afterZoom"][0] == "BUTTON:game.wasm"
    assert result["afterZoom"][-1].startswith("SPAN:") and len(result["afterZoom"]) == 3
    assert result["back"] == ["SPAN"]


@needs_node
def test_a_click_on_a_leaf_only_selects_it():
    result = run_on(sample_tree(), "leafclick")
    assert result["selected"] == 1
    assert result["crumbs"] == 0
    assert " bytes" in result["status"] and "of the file" in result["status"]


@needs_node
def test_backspace_and_escape_go_up_outside_the_search_box_only():
    result = run_on(sample_tree(), "keys")
    assert result["zoomed"] == 1
    assert result["typing"] == 1
    assert result["up"] == 0


@needs_node
def test_a_resize_is_one_redraw_per_frame():
    result = run_on(sample_tree(), "resize")
    assert result["queued"] == 1
    assert result["widest"] <= 200
    assert result["before"] > 0


def wide_tree(count=1000):
    tree = sample_tree()
    for index in range(count):
        tree.add(["code", "wide", f"leaf{index}"], 10 + index, 1)
    return tree


@needs_node
def test_a_node_with_1000_children_shows_200_rows_and_a_show_more_row():
    tree = wide_tree()
    result = run_on(tree, "wide")
    assert result["run"]["error"] is None
    # Only the root's first level is there at the start; the root is open
    assert result["atStart"] == ["game.wasm", "code", "data", "(headers)"]
    assert result["wideRows"] == 200
    assert result["moreText"] == "show 200 more (800 left)"
    assert result["afterMore"] == 400
    # A closed node keeps its rows in the DOM (hidden) and reopening makes none again
    assert result["hiddenBox"] is True
    assert result["reopened"] == result["opened"] + 200
    # A click on a name of a node with children zooms to it and selects it
    assert result["crumbs"][-1] == "wide" and result["selectedRows"] == ["wide"]
    # The bar behind a row is as wide as the node's share of the file
    assert result["bar"] == f"{700 / tree.total * 100:.2f}%"


@needs_node
def test_the_search_runs_after_a_pause_and_a_result_selects_and_opens_the_tree():
    result = run_on(wide_tree(), "search")
    assert result["run"]["error"] is None
    assert result["timersBefore"] == 0
    # Two keys make one live timer of 150 ms
    assert result["live"] == 1 and result["delays"] == [150, 150]
    assert result["hidden"] is False
    assert result["summary"] == "11 matches"
    assert result["results"][0] == "code::wide::leaf509" and "code::wide::leaf50" in result["results"]
    # A click on a result: the tree opened down to the leaf (making its row), selected and scrolled to, the treemap on its parent
    assert result["selectedRows"] == ["leaf509"] and result["scrolled"] == [1]
    assert result["crumbs"][-1] == "wide"
    assert "leaf509" in result["status"] and result["hiddenAfterClick"] is True
    # An empty box makes no timer and hides the list; nothing found says so; Escape clears the box
    assert result["liveAfterEmpty"] == 0 and result["hiddenWhenEmpty"] is True
    assert result["none"] == "no match"
    assert result["afterEscape"] == {"value": "", "hidden": True}


@needs_node
def test_the_diff_mode_draws_the_tiles_by_the_sign_of_the_change():
    result = run_on_diff("diff")
    assert result["run"]["error"] is None
    by_label = {tile["label"].rsplit(" ", 1)[0]: tile for tile in result["tiles"] if tile["label"]}
    # Colour is the class of the sign of the net change; the lightness variables of the template are the page's, not the script's
    assert by_label["code"]["classes"] == ["has-children", "shrank"]
    assert by_label["data"]["classes"] == ["grew"]
    assert by_label["Added"]["classes"] == ["nested", "grew"] and by_label["Removed"]["classes"] == ["nested", "shrank"]
    assert all(tile["background"] is None for tile in result["tiles"])
    # Five tiles: the two of the first level, then code's three nested ones
    assert sorted(tile["label"] for tile in result["tiles"]) == ["Added +30", "Removed -40", "code -30", "data +20", "ns -20"]
    # The tooltip: the full name, old -> new, delta and percent, the status of an added node
    added = next(tile for tile in result["tiles"] if tile["label"] == "Added +30")
    assert added["title"] == "Added\n0 -> 30 bytes\n+30 (new)\nadded"
    code = next(tile for tile in result["tiles"] if tile["label"] == "code -30")
    assert code["title"] == "code\n340 -> 310 bytes\n-30 (-8.8%)"


@needs_node
def test_the_diff_mode_header_and_rows_show_old_new_delta_and_percent():
    result = run_on_diff("diff")
    assert result["fileName"] == "old.wasm to new.wasm"
    assert result["totals"] == "old 840 bytes, new 830 bytes, -10 (-1.2%), 4 -> 4 functions"
    rows = {row["name"]: row for row in result["rows"]}
    # Only the root is open at the start: its row and the first level
    assert [row["name"] for row in result["rows"]] == ["new.wasm", "code", "data"]
    assert rows["code"]["cells"] == ["-30", "-8.8%", "340", "310"]
    assert rows["data"]["cells"] == ["+20", "+4.0%", "500", "520"]
    assert rows["code"]["tags"] == [] and rows["data"]["tags"] == []
    # The bar of a row is its weight over the root's: the churn of code (60 + 80 + 40 + 30) and of the root (that and data's 20)
    assert result["bar"] == f"{210 / 230 * 100:.2f}%"
    assert result["status"].startswith("new.wasm - ")


@needs_node
def test_the_diff_mode_tags_added_and_removed_rows_and_the_status_follows_a_click():
    result = run_on_diff("diff")
    assert result["statusAdded"] == "code::Added - 0 -> 30 bytes - +30 (new) - added"
    rows = {row["name"]: row for row in result["rowsAfter"]}
    assert rows["Added"]["tags"] == ["added"] and rows["Added"]["cells"] == ["+30", "new", "0", "30"]
    assert rows["Removed"]["tags"] == ["removed"] and rows["Removed"]["cells"] == ["-40", "-100%", "40", "0"]
    assert rows["ns"]["tags"] == []


@needs_node
def test_the_diff_mode_search_shows_the_delta_and_the_percent():
    result = run_on_diff("diff")
    assert result["results"] == [{"name": "code::ns::Grow", "cells": ["+60", "+60.0%"]}]
    assert result["statusSearch"] == "code::ns::Grow - 100 -> 160 bytes - +60 (+60.0%)"
    assert result["crumbs"] == ["new.wasm", " > ", "code", " > ", "ns"]


@needs_node
def test_an_unknown_format_names_both_formats_the_page_reads():
    _, layout, page = page_scripts(sample_tree())
    for key, found in (("format", "format 2"), ("diffFormat", "diffFormat 2")):
        result = run_scenario("plain", json.dumps({key: 2, "root": {}}), layout, page)
        assert result["run"]["error"] is None
        assert found in result["status"]
        assert "format 1" in result["status"] and "diffFormat 1" in result["status"]
        assert result["tiles"] == 0
    result = run_scenario("plain", json.dumps({"hello": 1}), layout, page)
    assert "no format" in result["status"]


def playwright_python():
    """The interpreter of the machine's Playwright venv, None when it is not installed (`tools/web/tests/CLAUDE.md`)."""
    if subprocess.run([sys.executable, str(SETUP_VENV), "--check"], capture_output=True).returncode != 0:
        return None
    answer = subprocess.run([sys.executable, str(SETUP_VENV), "--python"], capture_output=True, text=True)
    return answer.stdout.strip() or None


def test_the_page_of_a_built_module_passes_the_browser_smoke(tmp_path, capsys, table_demangler):
    python = playwright_python()
    if python is None:
        pytest.skip("the Playwright venv is not installed (python3 CI/scripts/setup_web_venv.py)")
    wasm = write_game(tmp_path)
    page = tmp_path / "size.html"
    assert wasm_size.main(["report", str(wasm), "--html", str(page)]) == 0
    capsys.readouterr()
    result = subprocess.run([python, str(SMOKE), str(page), "--search", "run"], capture_output=True, text=True, timeout=120)
    assert (result.returncode, result.stdout.strip()) == (0, "ok"), result.stdout + result.stderr


def test_the_diff_page_of_two_built_modules_passes_the_browser_smoke(tmp_path, capsys, table_demangler):
    python = playwright_python()
    if python is None:
        pytest.skip("the Playwright venv is not installed (python3 CI/scripts/setup_web_venv.py)")
    old = write_game(tmp_path, name="Old")
    new = write_game(tmp_path, name="New", bodies=(b"\x00" * 20 + b"\x0b", *BODIES[1:]))
    page = tmp_path / "diff.html"
    assert wasm_size.main(["compare", str(old), str(new), "--html", str(page)]) == 0
    capsys.readouterr()
    result = subprocess.run([python, str(SMOKE), str(page), "--search", "run"], capture_output=True, text=True, timeout=120)
    assert (result.returncode, result.stdout.strip()) == (0, "ok"), result.stdout + result.stderr
