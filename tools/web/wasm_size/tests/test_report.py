"""report.py: the page is built from the template, the two scripts and the tree JSON; the JSON must survive a script element."""

import json
import re

import pytest

import report
import wasm_diff
from page_fixtures import embedded_document, embedded_tree, read_page, sample_tree
from wasm_reader import WasmError
from wasm_tree import Node

NASTY_NAMES = [
    "evil</script><script>alert(1)</script>",
    "comment<!--open",
    'quote"s and back\\slash',
    "a&b &amp; <i>",
    "line break here",
    "café 日本語 \U0001f600",
]


def tree_dict(node):
    return {"name": node.name, "total": node.total, "count": node.count, "self": node.self_bytes,
            "children": [tree_dict(child) for child in node.sorted_children()]}


def test_the_data_round_trips_through_the_page():
    tree = sample_tree()
    assert tree_dict(embedded_tree(report.build_report(tree))) == tree_dict(tree)


def test_hostile_names_come_back_byte_for_byte():
    tree = sample_tree(NASTY_NAMES)
    page = report.build_report(tree)
    back = embedded_tree(page)
    code = back.children["code"]
    for name in NASTY_NAMES:
        assert name in code.children
    assert tree_dict(back) == tree_dict(tree)
    # The parser found three scripts and the data one is a single element: a name with `</script>` did not end it early
    reader = read_page(page)
    assert [id_ for id_, _ in reader.scripts] == ["report-data", None, None]
    data = reader.scripts[0][1]
    assert "</script" not in data.lower() and "<!--" not in data and " " not in data and " " not in data


def test_the_page_has_the_ids_the_script_needs():
    reader = read_page(report.build_report(sample_tree()))
    assert {"report-data", "search", "search-results", "breadcrumb", "treemap", "tree", "status"} <= reader.ids


def test_the_title_has_the_file_name_and_size_escaped():
    tree = Node("a<b>&.wasm")
    tree.add(["data"], 1234)
    page = report.build_report(tree)
    assert "<title>a&lt;b&gt;&amp;.wasm, 1,234 bytes</title>" in page


def test_the_page_needs_no_network():
    page = report.build_report(sample_tree(NASTY_NAMES))
    assert "://" not in page
    for pattern in (r"""["'(=]//""", r"\bsrc\s*=", r"\bhref\s*=", r"@import", r"\burl\s*\(", r"\bXMLHttpRequest\b", r"\bfetch\s*\("):
        assert not re.search(pattern, page), pattern


def test_the_markers_are_in_the_template_once_and_gone_from_the_page():
    template = report.TEMPLATE_FILE.read_text(encoding="utf-8")
    for name in report.MARKER_NAMES:
        assert template.count(f"/*@{name}@*/") == 1
    page = report.build_report(sample_tree())
    assert report.MARKER.search(page) is None


def test_a_marker_text_in_a_name_is_not_replaced_again():
    tree = sample_tree(["/*@PAGE_JS@*/", "/*@TITLE@*/"])
    assert "/*@PAGE_JS@*/" in embedded_tree(report.build_report(tree)).children["code"].children


@pytest.mark.parametrize("path", [report.LAYOUT_FILE, report.PAGE_FILE])
def test_the_script_files_hold_nothing_that_ends_a_script_element(path):
    text = path.read_text(encoding="utf-8").lower()
    assert "</script" not in text and "<!--" not in text
    assert report.MARKER.search(text) is None


def test_a_script_with_a_closing_tag_is_refused(tmp_path, monkeypatch):
    page_script = tmp_path / "page.js"
    page_script.write_text('var s = "</SCRIPT>";', encoding="utf-8")
    monkeypatch.setattr(report, "PAGE_FILE", page_script)
    with pytest.raises(WasmError, match="page.js"):
        report.build_report(sample_tree())


@pytest.mark.parametrize("name", report.MARKER_NAMES)
def test_a_template_without_a_marker_is_refused(tmp_path, monkeypatch, name):
    template = report.TEMPLATE_FILE.read_text(encoding="utf-8").replace(f"/*@{name}@*/", "")
    broken = tmp_path / "template.html"
    broken.write_text(template, encoding="utf-8")
    monkeypatch.setattr(report, "TEMPLATE_FILE", broken)
    with pytest.raises(WasmError, match=name):
        report.build_report(sample_tree())


def test_a_template_with_a_marker_twice_is_refused(tmp_path, monkeypatch):
    broken = tmp_path / "template.html"
    broken.write_text(report.TEMPLATE_FILE.read_text(encoding="utf-8") + "/*@PAGE_JS@*/", encoding="utf-8")
    monkeypatch.setattr(report, "TEMPLATE_FILE", broken)
    with pytest.raises(WasmError, match="PAGE_JS"):
        report.build_report(sample_tree())


# ---------------------------------------------------------------------------------------------------------------------------------
# the folding of small leaves


def folding_tree():
    tree = Node("m.wasm")
    for index, size in enumerate([500, 90, 40, 10, 5]):
        tree.add(["code", "ns", f"f{index}"], size, 1)
    tree.add(["code", "Tiny", "inner"], 3, 1)  # Tiny has a child: it stays whatever its size
    tree.add(["data"], 8)
    return tree


def test_folding_keeps_the_sums_and_counts_and_names_the_folded_leaf():
    folded = report.fold_small_leaves(folding_tree(), 50)
    namespace = folded.children["code"].children["ns"]
    assert sorted(namespace.children) == ["(3 smaller than 50 bytes)", "f0", "f1"]
    leaf = namespace.children["(3 smaller than 50 bytes)"]
    assert (leaf.total, leaf.count, leaf.children) == (55, 3, {})
    assert (folded.total, folded.count) == (folding_tree().total, 6)
    assert namespace.total == 645 and namespace.count == 5


def test_folding_never_folds_a_node_with_children_and_folds_small_top_leaves():
    folded = report.fold_small_leaves(folding_tree(), 50)
    assert "inner" not in folded.children["code"].children["Tiny"].children  # its only leaf is below the limit and goes
    assert "(1 smaller than 50 bytes)" in folded.children["code"].children["Tiny"].children
    assert "Tiny" in folded.children["code"].children
    assert "(1 smaller than 50 bytes)" in folded.children  # data is 8 bytes


def test_folded_totals_still_add_up():
    def check(node):
        if node.children:
            assert node.total == node.self_bytes + sum(child.total for child in node.children.values())
            assert node.count >= sum(child.count for child in node.children.values())
            for child in node.children.values():
                check(child)

    check(report.fold_small_leaves(folding_tree(), 50))


def test_min_bytes_zero_changes_nothing_and_the_source_tree_is_untouched():
    tree = folding_tree()
    before = json.dumps(tree.to_json())
    assert report.build_report(tree, 0) == report.build_report(tree)
    assert tree_dict(embedded_tree(report.build_report(tree, 0))) == tree_dict(tree)
    report.build_report(tree, 1000)
    assert json.dumps(tree.to_json()) == before


def test_min_bytes_makes_the_page_smaller():
    assert len(report.build_report(folding_tree(), 50)) < len(report.build_report(folding_tree()))


# ---------------------------------------------------------------------------------------------------------------------------------
# the hint, the file


def test_page_note_only_for_a_large_page():
    assert report.page_note("x" * report.LARGE_PAGE_BYTES) is None
    note = report.page_note("x" * 38_200_000)
    assert note == f"the page is 38.2 MB; --min-bytes {report.FOLD_HINT_BYTES} folds the small functions"


def test_write_report_writes_a_readable_utf8_file_with_unix_line_ends(tmp_path):
    path = tmp_path / "size.html"
    size = report.write_report(path, sample_tree(NASTY_NAMES))
    data = path.read_bytes()
    assert size == len(data)
    assert b"\r" not in data
    assert data.decode("utf-8") == report.build_report(sample_tree(NASTY_NAMES))
    assert data.startswith(b"<!doctype html>")


def test_write_report_into_a_missing_folder_is_a_wasm_error_with_the_path(tmp_path):
    path = tmp_path / "missing" / "size.html"
    with pytest.raises(WasmError, match="missing"):
        report.write_report(path, sample_tree())


def sample_diff(names=()):
    old = sample_tree()
    new = sample_tree(names)
    new.add(["data"], 100)
    return wasm_diff.diff_trees(old, new)


def test_the_diff_data_round_trips_through_the_page():
    diff = sample_diff()
    page = report.build_diff_report(diff, "old.wasm", "game.wasm")
    assert embedded_document(page) == wasm_diff.to_json(diff, "old.wasm", "game.wasm")


def test_hostile_names_in_a_diff_come_back_byte_for_byte():
    diff = sample_diff(NASTY_NAMES)
    page = report.build_diff_report(diff, "o<ld>.wasm", "n</script>.wasm")
    document = embedded_document(page)
    assert document == wasm_diff.to_json(diff, "o<ld>.wasm", "n</script>.wasm")
    code = next(child for child in document["root"]["children"] if child["name"] == "code")
    assert {child["name"] for child in code["children"]} >= set(NASTY_NAMES)
    assert [id_ for id_, _ in read_page(page).scripts] == ["report-data", None, None]


def test_the_diff_page_needs_no_network_and_has_no_marker_left():
    page = report.build_diff_report(sample_diff(NASTY_NAMES), "old.wasm", "new.wasm")
    assert "://" not in page and report.MARKER.search(page) is None
    for pattern in (r"""["'(=]//""", r"\bsrc\s*=", r"\bhref\s*=", r"\burl\s*\("):
        assert not re.search(pattern, page), pattern


def test_the_diff_title_has_both_names_and_the_signed_delta_escaped():
    page = report.build_diff_report(sample_diff(), "a<b>.wasm", "c.wasm")
    assert "<title>a&lt;b&gt;.wasm to c.wasm, +100 bytes</title>" in page


def test_a_diff_min_bytes_folds_the_small_changes_and_keeps_the_delta():
    diff = sample_diff(["x", "y"])
    folded = embedded_document(report.build_diff_report(diff, "o", "n", 10_000))
    assert folded["root"]["delta"] == diff.delta
    assert len(json.dumps(folded)) < len(json.dumps(wasm_diff.to_json(diff, "o", "n")))
