"""wasm_size.py: the `size` command, the one line the benchmark `web-size` reads."""

import json

import pytest
import wasm_fixtures as fx
from conftest import one_line_failure, run, write_game

import wasm_size

SKIPPED = 77


def write_pair(folder, wasm_bytes=None, data_bytes=b"packed content", name="Game"):
    wasm = folder / f"{name}.wasm"
    wasm.write_bytes(fx.module(bodies=(b"\x00\x0b",)) if wasm_bytes is None else wasm_bytes)
    data = folder / f"{name}.data"
    data.write_bytes(data_bytes)
    return wasm, data


def test_the_line_holds_the_sizes_of_the_two_files_and_their_sum(tmp_path, capsys):
    wasm, data = write_pair(tmp_path, data_bytes=b"d" * 1234)
    code, out, err = run(capsys, "size", str(wasm))
    assert (code, err) == (0, "")
    assert json.loads(out) == {"wasmBytes": wasm.stat().st_size, "dataBytes": 1234, "totalBytes": wasm.stat().st_size + 1234}


def test_the_output_is_one_line_of_json(tmp_path, capsys):
    wasm, _ = write_pair(tmp_path)
    _, out, _ = run(capsys, "size", str(wasm))
    assert out.count("\n") == 1 and out.endswith("\n")
    assert list(json.loads(out)) == ["wasmBytes", "dataBytes", "totalBytes"]


def test_data_names_a_file_that_is_not_beside_the_wasm(tmp_path, capsys):
    wasm, data = write_pair(tmp_path, data_bytes=b"beside")
    elsewhere = tmp_path / "other" / "pack.bin"
    elsewhere.parent.mkdir()
    elsewhere.write_bytes(b"x" * 7)
    _, out, _ = run(capsys, "size", str(wasm), "--data", str(elsewhere))
    assert json.loads(out)["dataBytes"] == 7
    data.unlink()
    code, out, _ = run(capsys, "size", str(wasm), "--data", str(elsewhere))
    assert code == 0 and json.loads(out)["dataBytes"] == 7


@pytest.mark.parametrize("name", ["Game", "Game.v1.2", "my game"])
def test_the_default_data_is_the_sibling_by_stem(tmp_path, capsys, name):
    wasm = tmp_path / f"{name}.wasm"
    wasm.write_bytes(fx.module())
    (tmp_path / f"{name}.data").write_bytes(b"12345")
    (tmp_path / "Other.data").write_bytes(b"1")
    _, out, _ = run(capsys, "size", str(wasm))
    assert json.loads(out)["dataBytes"] == 5


def test_the_smallest_module_has_a_size(tmp_path, capsys):
    wasm, _ = write_pair(tmp_path, wasm_bytes=fx.HEADER, data_bytes=b"")
    code, out, _ = run(capsys, "size", str(wasm))
    assert code == 0 and json.loads(out) == {"wasmBytes": 8, "dataBytes": 0, "totalBytes": 8}


@pytest.mark.parametrize("which", ["wasm", "data"])
def test_a_missing_file_is_one_line_and_exit_1(tmp_path, capsys, which):
    wasm, data = write_pair(tmp_path)
    (wasm if which == "wasm" else data).unlink()
    err = one_line_failure(capsys, "size", str(wasm))
    assert str(wasm if which == "wasm" else data) in err


@pytest.mark.parametrize("content", [b"", b"not a wasm file at all", b"\x00as"])
def test_a_file_that_is_not_wasm_is_one_line_and_exit_1(tmp_path, capsys, content):
    wasm, _ = write_pair(tmp_path, wasm_bytes=content)
    assert "not a .wasm file" in one_line_failure(capsys, "size", str(wasm))


def test_a_folder_is_not_a_file(tmp_path, capsys):
    wasm, _ = write_pair(tmp_path)
    one_line_failure(capsys, "size", str(wasm), "--data", str(tmp_path))


@pytest.mark.parametrize("which", ["wasm", "data", "both"])
def test_skip_missing_is_exit_77_with_a_skip_line_on_stdout(tmp_path, capsys, which):
    wasm, data = write_pair(tmp_path)
    for path, name in ((wasm, "wasm"), (data, "data")):
        if which in (name, "both"):
            path.unlink()
    code, out, err = run(capsys, "size", str(wasm), "--skip-missing")
    assert (code, err) == (SKIPPED, "")
    assert out.count("\n") == 1 and out.startswith(f"{wasm_size.SKIP_PREFIX} ") and "build the preset first" in out


def test_the_constants_are_the_runners_convention():
    assert (wasm_size.EXIT_SKIPPED, wasm_size.SKIP_PREFIX) == (SKIPPED, "skip:")


def test_skip_missing_does_not_hide_a_broken_file(tmp_path, capsys):
    wasm, _ = write_pair(tmp_path, wasm_bytes=b"garbage")
    code, out, err = run(capsys, "size", str(wasm), "--skip-missing")
    assert (code, out) == (1, "") and err.startswith("wasm_size: ")


def test_skip_missing_with_the_files_present_prints_the_sizes(tmp_path, capsys):
    wasm, _ = write_pair(tmp_path)
    code, out, _ = run(capsys, "size", str(wasm), "--skip-missing")
    assert code == 0 and json.loads(out)["dataBytes"] == len(b"packed content")


def test_the_files_are_only_read(tmp_path, capsys):
    wasm = write_game(tmp_path)
    (tmp_path / "Game.data").write_bytes(b"data")
    before = {path.name: path.read_bytes() for path in tmp_path.iterdir()}
    run(capsys, "size", str(wasm))
    assert {path.name: path.read_bytes() for path in tmp_path.iterdir()} == before
