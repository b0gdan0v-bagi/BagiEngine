"""wasm_size.py compare: two built modules (or saved trees) in, the text and the JSON of their difference out."""

import json

import pytest
from conftest import BODIES, one_line_failure, run, write_game
from page_fixtures import embedded_document

from wasm_tree import Node

# `run(int)` grows from 4 to 21 bytes and a fifth function appears
GROWN = (b"\x00" * 20 + b"\x0b", *BODIES[1:])
FIVE = (*GROWN, b"\x00" * 5 + b"\x0b")
FIVE_SYMBOLS = "0:_ZA\n1:_ZB\n2:_ZC\n3:_ZD\n4:ns::Foo::added()\n"


def write_pair(folder):
    """`Old.wasm` and `New.wasm` with a map each, in one folder."""
    old = write_game(folder, name="Old")
    new = write_game(folder, name="New", bodies=FIVE, symbols=FIVE_SYMBOLS)
    return old, new


def test_the_text_names_what_grew_and_what_appeared(tmp_path, capsys, table_demangler):
    old, new = write_pair(tmp_path)
    code, out, err = run(capsys, "compare", str(old), str(new), "--depth", "6")
    assert (code, err) == (0, "")
    delta = new.stat().st_size - old.stat().st_size
    lines = out.splitlines()
    assert lines[0].startswith(f"New.wasm: {old.stat().st_size:,} -> {new.stat().st_size:,} bytes, +{delta:,} (")
    assert lines[0].endswith("4 -> 5 functions")
    grown = next(line for line in lines if line.endswith("run(int)"))
    assert grown.split()[:2] == ["+17", "+340.0%"]
    added = next(line for line in lines if line.endswith("added()"))
    assert added.split()[:2] == ["+7", "new"]
    assert "biggest single changes:" in lines
    # `bar()` and `stop()` did not change
    assert not any(line.endswith(("bar()", "stop()")) for line in lines)


def test_a_wasm_against_a_saved_tree_gives_the_text_of_two_wasm(tmp_path, capsys, table_demangler):
    old, new = write_pair(tmp_path)
    saved = tmp_path / "old.json"
    assert run(capsys, "tree", str(old), "--depth", "0", "--json", str(saved))[0] == 0
    both = run(capsys, "compare", str(old), str(new))
    mixed = run(capsys, "compare", str(saved), str(new))
    assert both[0] == 0 and mixed == both


def test_two_saved_trees_need_no_demangler_and_no_map(tmp_path, capsys, table_demangler):
    old, new = write_pair(tmp_path)
    for wasm in (old, new):
        run(capsys, "tree", str(wasm), "--depth", "0", "--json", str(tmp_path / f"{wasm.stem}.json"))
    assert run(capsys, "compare", str(tmp_path / "Old.json"), str(tmp_path / "New.json"))[1].startswith("New.wasm: ")


def test_equal_files_say_there_is_no_difference(tmp_path, capsys, table_demangler):
    wasm = write_game(tmp_path)
    code, out, err = run(capsys, "compare", str(wasm), str(wasm))
    assert (code, err) == (0, "")
    assert out == f"no difference: Game.wasm, {wasm.stat().st_size:,} bytes, 4 functions\n"


def test_the_json_is_the_diff_and_its_root_delta_is_the_size_difference(tmp_path, capsys, table_demangler):
    old, new = write_pair(tmp_path)
    target = tmp_path / "diff.json"
    code, out, _ = run(capsys, "compare", str(old), str(new), "--json", str(target))
    assert code == 0 and out
    document = json.loads(target.read_text(encoding="utf-8"))
    assert (document["diffFormat"], document["old"], document["new"]) == (1, "Old.wasm", "New.wasm")
    assert document["root"]["delta"] == new.stat().st_size - old.stat().st_size == document["newSize"] - document["oldSize"]
    assert document["root"]["name"] == "New.wasm"
    with pytest.raises(Exception, match="not a wasm_size tree"):
        Node.from_json(document)


def test_min_bytes_drops_from_the_text_and_folds_in_the_json(tmp_path, capsys, table_demangler):
    old, new = write_pair(tmp_path)
    target = tmp_path / "diff.json"
    code, out, _ = run(capsys, "compare", str(old), str(new), "--depth", "6", "--min-bytes", "10", "--json", str(target))
    assert code == 0 and "added()" not in out and "run(int)" in out
    text = target.read_text(encoding="utf-8")
    assert "added()" not in text and "(1 smaller changes)" in text
    assert json.loads(text)["root"]["delta"] == new.stat().st_size - old.stat().st_size


def test_leaves_zero_and_top_shape_the_text(tmp_path, capsys, table_demangler):
    old, new = write_pair(tmp_path)
    _, out, _ = run(capsys, "compare", str(old), str(new), "--leaves", "0", "--top", "1", "--depth", "6")
    assert "biggest single changes:" not in out
    assert any(line.endswith("more") for line in out.splitlines())


def test_the_symbol_options_name_maps_that_are_not_beside_the_files(tmp_path, capsys, table_demangler):
    old = write_game(tmp_path, name="Old", symbols=None)
    new = write_game(tmp_path, name="New", symbols=None, bodies=FIVE)
    old_map = tmp_path / "old-map.txt"
    old_map.write_text("0:_ZA\n1:_ZB\n2:_ZC\n3:_ZD\n", encoding="utf-8")
    new_map = tmp_path / "new-map.txt"
    new_map.write_text(FIVE_SYMBOLS, encoding="utf-8")
    code, out, err = run(
        capsys, "compare", str(old), str(new), "--symbols-old", str(old_map), "--symbols-new", str(new_map), "--depth", "6"
    )
    assert (code, err) == (0, "") and "run(int)" in out and "added()" in out


def test_symbols_for_a_saved_tree_are_refused_naming_the_option(tmp_path, capsys, table_demangler):
    old, new = write_pair(tmp_path)
    saved = tmp_path / "old.json"
    run(capsys, "tree", str(old), "--depth", "0", "--json", str(saved))
    err = one_line_failure(capsys, "compare", str(saved), str(new), "--symbols-old", str(old))
    assert "--symbols-old" in err
    err = one_line_failure(capsys, "compare", str(new), str(saved), "--symbols-new", str(old))
    assert "--symbols-new" in err


def test_a_missing_input_a_bad_json_and_a_non_wasm_are_one_line_and_exit_1(tmp_path, capsys, table_demangler):
    wasm = write_game(tmp_path)
    bad_json = tmp_path / "bad.json"
    bad_json.write_text("not json", encoding="utf-8")
    not_wasm = tmp_path / "Bad.wasm"
    not_wasm.write_bytes(b"not a wasm file at all")
    for broken in (tmp_path / "nothing.wasm", tmp_path / "nothing.json", bad_json, not_wasm):
        one_line_failure(capsys, "compare", str(broken), str(wasm))
        one_line_failure(capsys, "compare", str(wasm), str(broken))


def test_a_bad_symbol_map_is_one_line_and_exit_1(tmp_path, capsys, table_demangler):
    old = write_game(tmp_path, name="Old", symbols="0:_ZA\nnot a line\n")
    new = write_game(tmp_path, name="New")
    assert "line 2" in one_line_failure(capsys, "compare", str(old), str(new))


def test_a_json_that_cannot_be_written_is_one_line_and_exit_1(tmp_path, capsys, table_demangler):
    old, new = write_pair(tmp_path)
    err = one_line_failure(capsys, "compare", str(old), str(new), "--json", str(tmp_path / "no" / "such" / "diff.json"))
    assert "diff.json" in err


def test_the_command_writes_only_the_json(tmp_path, capsys, table_demangler):
    old, new = write_pair(tmp_path)
    before = {path.name: path.read_bytes() for path in tmp_path.iterdir()}
    run(capsys, "compare", str(old), str(new))
    assert {path.name: path.read_bytes() for path in tmp_path.iterdir()} == before
    run(capsys, "compare", str(old), str(new), "--json", str(tmp_path / "diff.json"))
    after = {path.name: path.read_bytes() for path in tmp_path.iterdir() if path.name != "diff.json"}
    assert after == before


def test_an_input_with_no_names_warns_once_and_names_itself(tmp_path, capsys, table_demangler):
    old = write_game(tmp_path, name="Old")
    nameless = write_game(tmp_path, name="New", symbols=None, bodies=FIVE)
    code, out, err = run(capsys, "compare", str(old), str(nameless))
    assert code == 0 and out
    assert err.count("\n") == 1 and err.startswith(f"wasm_size: warning: {nameless}: no symbol map and no name section")
    both = write_game(tmp_path, name="Both", symbols=None)
    _, _, err = run(capsys, "compare", str(nameless), str(both))
    assert [line.split(": ")[2] for line in err.splitlines()] == [str(nameless), str(both)]


def test_two_inputs_of_one_file_name_in_different_folders_are_told_apart(tmp_path, capsys, table_demangler):
    first, second = tmp_path / "first", tmp_path / "second"
    first.mkdir()
    second.mkdir()
    old = write_game(first, symbols=None)
    new = write_game(second, symbols=None)
    _, _, err = run(capsys, "compare", str(old), str(new))
    lines = err.splitlines()
    assert len(lines) == 2 and lines[0] != lines[1]
    assert str(old) in lines[0] and str(new) in lines[1]


def test_html_of_two_wasm_and_of_two_saved_trees_hold_the_same_data(tmp_path, capsys, table_demangler):
    old, new = write_pair(tmp_path)
    for wasm in (old, new):
        run(capsys, "tree", str(wasm), "--depth", "0", "--json", str(tmp_path / f"{wasm.stem}.json"))
    from_wasm = tmp_path / "wasm.html"
    from_json = tmp_path / "json.html"
    code, out, err = run(capsys, "compare", str(old), str(new), "--html", str(from_wasm))
    assert (code, err) == (0, "") and out.startswith(f"wrote {from_wasm} (")
    assert run(capsys, "compare", str(tmp_path / "Old.json"), str(tmp_path / "New.json"), "--html", str(from_json))[0] == 0
    document = embedded_document(from_wasm.read_text(encoding="utf-8"))
    assert document == embedded_document(from_json.read_text(encoding="utf-8"))
    assert document["diffFormat"] == 1 and document["root"]["delta"] == new.stat().st_size - old.stat().st_size


def test_html_into_an_unwritable_place_is_one_line_and_exit_1(tmp_path, capsys, table_demangler):
    old, new = write_pair(tmp_path)
    err = one_line_failure(capsys, "compare", str(old), str(new), "--html", str(tmp_path / "no" / "such" / "diff.html"))
    assert "diff.html" in err


def test_html_writes_only_the_page(tmp_path, capsys, table_demangler):
    old, new = write_pair(tmp_path)
    before = {path.name: path.read_bytes() for path in tmp_path.iterdir()}
    run(capsys, "compare", str(old), str(new), "--html", str(tmp_path / "diff.html"))
    assert {path.name: path.read_bytes() for path in tmp_path.iterdir() if path.name != "diff.html"} == before
