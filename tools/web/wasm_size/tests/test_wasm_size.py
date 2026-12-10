"""wasm_size.py: the whole `tree` command on built modules, with a symbol map and a fake demangler."""

import json

import conftest
import pytest
import wasm_fixtures as fx

import wasm_names
import wasm_size
from test_report import embedded_tree
from wasm_tree import Node

NAMES = {"_ZA": "ns::Foo::run(int)", "_ZB": "ns::Foo::stop()", "_ZC": "ns::bar()", "_ZD": "memcpy"}
TABLE_DEMANGLER = f"""\
table = {NAMES!r}
for line in data.split("\\n")[:-1]:
    print(table.get(line, line))
"""
BODIES = tuple(b"\x00" * (3 * (i + 1)) + b"\x0b" for i in range(4))


def write_game(folder, symbols="0:_ZA\n1:_ZB\n2:_ZC\n3:_ZD\n", name_section=None):
    """`Game.wasm` of four functions and, when `symbols` is not None, `Game.html.symbols` beside it."""
    customs = (fx.name_section(name_section),) if name_section else ()
    wasm = folder / "Game.wasm"
    wasm.write_bytes(fx.module(bodies=BODIES, data=(fx.active_segment(b"hello"),), customs_after=customs))
    if symbols is not None:
        (folder / "Game.html.symbols").write_text(symbols, encoding="utf-8")
    return wasm


@pytest.fixture
def table_demangler(tmp_path_factory, monkeypatch):
    exe = conftest.make_demangler(tmp_path_factory.mktemp("demangler"), TABLE_DEMANGLER)
    monkeypatch.setattr(wasm_names, "find_demangler", lambda *args, **kwargs: exe)
    return exe


def run(capsys, *args):
    code = wasm_size.main(list(args))
    captured = capsys.readouterr()
    return code, captured.out, captured.err


def test_the_tree_is_printed_with_bytes_and_shares(tmp_path, capsys, table_demangler):
    wasm = write_game(tmp_path)
    code, out, err = run(capsys, "tree", str(wasm), "--depth", "6")
    assert (code, err) == (0, "")
    lines = out.splitlines()
    assert "name" in lines[0]
    assert lines[1].split()[:3] == [f"{wasm.stat().st_size:,}", "100.0%", "100.0%"]
    assert "Game.wasm  [4 functions]" in lines[1]
    # Indented one level per depth: the file, `code`, `ns`, `Foo`, the leaf
    assert any(line.endswith("          run(int)") for line in lines)
    assert any(line.endswith("      ns  [3 functions]") for line in lines)
    assert any(line.endswith("    data") for line in lines)
    assert any(line.endswith("    (C and runtime)") for line in lines)


def test_the_depth_cuts_the_levels_and_the_top_says_how_many_are_left(tmp_path, capsys, table_demangler):
    wasm = write_game(tmp_path)
    _, out, _ = run(capsys, "tree", str(wasm), "--depth", "1", "--top", "2")
    lines = out.splitlines()
    assert len(lines) == 1 + 1 + 2 + 1
    assert "Foo" not in out and not any(line.endswith("ns  [3 functions]") for line in lines)
    assert lines[-1].endswith("... 3 more")


def test_min_bytes_hides_the_small_children_into_the_more_line(tmp_path, capsys, table_demangler):
    wasm = write_game(tmp_path)
    _, out, _ = run(capsys, "tree", str(wasm), "--depth", "1", "--min-bytes", "30")
    lines = out.splitlines()
    assert len(lines) == 4 and lines[2].endswith("code  [4 functions]") and lines[3].endswith("... 4 more")


def test_the_json_is_the_whole_tree_and_reads_back(tmp_path, capsys, table_demangler):
    wasm = write_game(tmp_path)
    target = tmp_path / "out" / "tree.json"
    target.parent.mkdir()
    code, out, _ = run(capsys, "tree", str(wasm), "--depth", "0", "--json", str(target))
    assert code == 0 and len(out.splitlines()) == 2
    tree = Node.from_json(json.loads(target.read_text(encoding="utf-8")))
    assert tree.name == "Game.wasm" and tree.total == wasm.stat().st_size
    assert tree.children["code"].children["ns"].children["Foo"].children["run(int)"].count == 1


def test_the_command_writes_nothing_beside_the_wasm(tmp_path, capsys, table_demangler):
    wasm = write_game(tmp_path)
    before = {path.name: path.read_bytes() for path in tmp_path.iterdir()}
    run(capsys, "tree", str(wasm))
    assert {path.name: path.read_bytes() for path in tmp_path.iterdir()} == before


def test_symbols_option_names_a_map_that_is_not_beside_the_file(tmp_path, capsys, table_demangler):
    wasm = write_game(tmp_path, symbols=None)
    other = tmp_path / "elsewhere.txt"
    other.write_text("0:_ZA\n1:_ZB\n2:_ZC\n3:_ZD\n", encoding="utf-8")
    code, out, err = run(capsys, "tree", str(wasm), "--symbols", str(other), "--depth", "5")
    assert code == 0 and err == "" and "run(int)" in out


def test_a_file_with_no_names_says_so_once(tmp_path, capsys, table_demangler):
    wasm = write_game(tmp_path, symbols=None)
    code, out, err = run(capsys, "tree", str(wasm))
    assert code == 0 and "(unnamed)" in out
    assert err.count("\n") == 1 and "no symbol map and no name section" in err and "func[<index>]" in err


def test_the_name_section_is_the_fallback_without_a_map(tmp_path, capsys, table_demangler):
    wasm = write_game(tmp_path, symbols=None, name_section={0: "ns::Foo::run(int)", 1: "ns::Foo::stop()", 2: "ns::bar()", 3: "memcpy"})
    code, out, err = run(capsys, "tree", str(wasm), "--depth", "5")
    assert (code, err) == (0, "") and "stop()" in out


def test_without_a_demangler_the_names_stay_and_one_warning_is_printed(tmp_path, capsys, monkeypatch):
    monkeypatch.setattr(wasm_names, "find_demangler", lambda *args, **kwargs: None)
    wasm = write_game(tmp_path)
    code, out, err = run(capsys, "tree", str(wasm), "--depth", "2")
    assert code == 0 and "(not demangled)" in out
    assert err.count("\n") == 1 and "names stay mangled" in err


def test_a_missing_file_is_one_line_and_exit_1(tmp_path, capsys):
    code, out, err = run(capsys, "tree", str(tmp_path / "nothing.wasm"))
    assert (code, out) == (1, "")
    assert err.startswith("wasm_size: ") and err.count("\n") == 1 and "Traceback" not in err


@pytest.mark.parametrize("content", [b"", b"not a wasm file at all", b"\x00asm\x01\x00\x00\x00\x0a\xff\xff\xff\xff\x0f"])
def test_a_file_that_is_not_a_wasm_is_one_line_and_exit_1(tmp_path, capsys, content):
    wasm = tmp_path / "Bad.wasm"
    wasm.write_bytes(content)
    code, out, err = run(capsys, "tree", str(wasm))
    assert (code, out) == (1, "")
    assert err.startswith("wasm_size: ") and err.count("\n") == 1 and "Traceback" not in err


def test_a_bad_symbol_map_names_its_line(tmp_path, capsys):
    wasm = write_game(tmp_path, symbols="0:_ZA\nnot a line\n")
    code, _, err = run(capsys, "tree", str(wasm))
    assert code == 1 and "line 2" in err


def test_a_json_that_cannot_be_written_is_exit_1(tmp_path, capsys, table_demangler):
    wasm = write_game(tmp_path)
    code, _, err = run(capsys, "tree", str(wasm), "--json", str(tmp_path / "no" / "such" / "tree.json"))
    assert code == 1 and err.startswith("wasm_size: ")


def test_report_writes_a_page_whose_data_is_the_tree(tmp_path, capsys, table_demangler):
    wasm = write_game(tmp_path)
    page = tmp_path / "size.html"
    code, out, err = run(capsys, "report", str(wasm), "--html", str(page))
    assert (code, err) == (0, "")
    size = wasm.stat().st_size
    assert out == f"wrote {page} ({page.stat().st_size / 1_000_000:.1f} MB) for Game.wasm: {size:,} bytes, 4 functions\n"
    tree = embedded_tree(page.read_text(encoding="utf-8"))
    assert tree.name == "Game.wasm" and tree.total == size
    assert tree.children["code"].children["ns"].children["Foo"].children["run(int)"].count == 1


def test_report_of_a_saved_tree_is_the_page_of_the_wasm(tmp_path, capsys, table_demangler):
    wasm = write_game(tmp_path)
    saved = tmp_path / "tree.json"
    run(capsys, "tree", str(wasm), "--depth", "0", "--json", str(saved))
    from_wasm, from_json = tmp_path / "a.html", tmp_path / "b.html"
    assert run(capsys, "report", str(wasm), "--html", str(from_wasm))[0] == 0
    code, out, err = run(capsys, "report", str(saved), "--html", str(from_json))
    assert (code, err) == (0, "") and "for Game.wasm:" in out
    assert from_json.read_bytes() == from_wasm.read_bytes()


def test_report_min_bytes_folds_the_small_functions_and_keeps_the_totals(tmp_path, capsys, table_demangler):
    wasm = write_game(tmp_path)
    page = tmp_path / "size.html"
    assert run(capsys, "report", str(wasm), "--html", str(page), "--min-bytes", "20")[0] == 0
    tree = embedded_tree(page.read_text(encoding="utf-8"))
    assert tree.total == wasm.stat().st_size and tree.count == 4
    assert any(name.endswith("smaller than 20 bytes)") for name in tree.children["code"].children["ns"].children["Foo"].children)


def test_report_leaves_the_wasm_and_the_symbol_map_as_they_were(tmp_path, capsys, table_demangler):
    wasm = write_game(tmp_path)
    before = {path.name: path.read_bytes() for path in tmp_path.iterdir()}
    run(capsys, "report", str(wasm), "--html", str(tmp_path / "out.html"))
    assert {path.name: path.read_bytes() for path in tmp_path.iterdir() if path.name != "out.html"} == before


def test_report_symbols_option_names_a_map_that_is_not_beside_the_file(tmp_path, capsys, table_demangler):
    wasm = write_game(tmp_path, symbols=None)
    other = tmp_path / "elsewhere.txt"
    other.write_text("0:_ZA\n1:_ZB\n2:_ZC\n3:_ZD\n", encoding="utf-8")
    page = tmp_path / "size.html"
    code, _, err = run(capsys, "report", str(wasm), "--html", str(page), "--symbols", str(other))
    assert (code, err) == (0, "") and "run(int)" in page.read_text(encoding="utf-8")


def one_line_failure(capsys, *args):
    code, out, err = run(capsys, *args)
    assert (code, out) == (1, "")
    assert err.startswith("wasm_size: ") and err.count("\n") == 1 and "Traceback" not in err
    return err


def test_report_of_a_missing_input_is_one_line_and_exit_1(tmp_path, capsys):
    one_line_failure(capsys, "report", str(tmp_path / "nothing.wasm"), "--html", str(tmp_path / "out.html"))
    one_line_failure(capsys, "report", str(tmp_path / "nothing.json"), "--html", str(tmp_path / "out.html"))
    assert not (tmp_path / "out.html").exists()


@pytest.mark.parametrize(
    "content",
    ["not json at all", '{"format": 2, "root": {}}', '{"format": 1}', "[1, 2]", '{"format": 1, "root": {"name": "x"}}'],
)
def test_report_of_a_saved_tree_that_cannot_be_read_is_one_line_and_exit_1(tmp_path, capsys, content):
    saved = tmp_path / "tree.json"
    saved.write_text(content, encoding="utf-8")
    one_line_failure(capsys, "report", str(saved), "--html", str(tmp_path / "out.html"))
    assert not (tmp_path / "out.html").exists()


def test_report_refuses_symbols_for_a_saved_tree(tmp_path, capsys):
    saved = tmp_path / "tree.json"
    saved.write_text(json.dumps(Node("x.wasm").to_json()), encoding="utf-8")
    err = one_line_failure(capsys, "report", str(saved), "--html", str(tmp_path / "out.html"), "--symbols", str(saved))
    assert "--symbols" in err


def test_report_into_an_unwritable_place_is_one_line_and_exit_1(tmp_path, capsys, table_demangler):
    wasm = write_game(tmp_path)
    err = one_line_failure(capsys, "report", str(wasm), "--html", str(tmp_path / "no" / "such" / "size.html"))
    assert "size.html" in err


def test_report_needs_the_html_option():
    with pytest.raises(SystemExit) as stop:
        wasm_size.main(["report", "x.wasm"])
    assert stop.value.code == 2


def test_a_command_is_required():
    with pytest.raises(SystemExit) as stop:
        wasm_size.main([])
    assert stop.value.code == 2

