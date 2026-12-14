"""`artgen.py stock`: a model somebody else made, with its attribution. The refusals and `--dry-run` need no engine; the case that
takes a file through the real editor (the Debug BagiStress) is skipped when that build is missing or has no editor."""

import contextlib
import json
import subprocess
import sys
from pathlib import Path

import pytest

ARTGEN_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ARTGEN_DIR))
sys.path.insert(0, str(ARTGEN_DIR.parent / "control"))

import artgen  # noqa: E402
import artgen_import  # noqa: E402
import artgen_stock  # noqa: E402
import headless_check  # noqa: E402
from artgen_generators import tiny_glb  # noqa: E402
from test_artgen_headless import debug_stress_executable  # noqa: E402
from test_artgen_import import ImportEditor  # noqa: E402
from test_artgen_model import REFUSES, stand_in  # noqa: E402

ENGINE_ROOT = ARTGEN_DIR.parents[1]
STRESS = headless_check.STRESS_GAME_ROOT
BUNDLE = ENGINE_ROOT / "CI" / "scripts" / "third_party_notices_bundle.py"
FIELDS = {"name": "zz_stock_rook", "title": "Old rook", "author": "Jane Doe", "source": "https://example.com/rook", "licence": "CC-BY-4.0"}


def arguments(file, game_root, *flags, **change):
    words = ["stock", str(file), "--game-root", str(game_root)]
    for key, value in {**FIELDS, **change}.items():
        words += [f"--{key}", value]
    return words + list(flags)


def everything_under(folder):
    return sorted(path.relative_to(folder).as_posix() for path in folder.rglob("*"))


@pytest.fixture
def game(tmp_path):
    root = tmp_path / "game"
    (root / "assets").mkdir(parents=True)
    return root


@pytest.fixture
def model(tmp_path):
    file = tmp_path / "Rook.glb"
    file.write_bytes(tiny_glb((200, 180, 120)))
    return file


@pytest.fixture(autouse=True)
def no_configured_engine(monkeypatch):
    monkeypatch.setattr(artgen.artgen_model, "engine_program", lambda explicit=None: explicit)


def test_a_dry_run_lists_the_file_and_writes_nothing(game, model, capsys):
    before = everything_under(game)
    assert artgen.main(arguments(model, game, "--dry-run")) == artgen.EXIT_OK
    output = capsys.readouterr().out
    assert "assets/artgen/zz_stock_rook.glb" in output
    assert "a row in THIRD_PARTY_NOTICES.md" in output
    assert artgen.main(arguments(model, game, "--dry-run", licence="CC0-1.0")) == artgen.EXIT_OK
    assert "no row in THIRD_PARTY_NOTICES.md" in capsys.readouterr().out
    assert everything_under(game) == before


@pytest.mark.parametrize("change", [{"licence": "CC-BY-NC-4.0"}, {"title": "a | b"}, {"author": "a`b"}, {"source": "a\nb"},
                                    {"title": " "}, {"name": "../rook"}])
def test_a_field_that_cannot_stand_in_the_notices_is_refused(game, model, capsys, change):
    before = everything_under(game)
    assert artgen.main(arguments(model, game, "--dry-run", **change)) == artgen.EXIT_USAGE
    assert capsys.readouterr().err.startswith("error: ")
    assert everything_under(game) == before


def test_a_taken_name_needs_replace(game, model, capsys):
    held = game / "assets" / "artgen"
    held.mkdir()
    (held / "zz_stock_rook.glb").write_bytes(b"x")
    assert artgen.main(arguments(model, game, "--dry-run")) == artgen.EXIT_USAGE
    assert "--replace" in capsys.readouterr().err
    assert artgen.main(arguments(model, game, "--dry-run", "--replace")) == artgen.EXIT_OK


def test_a_file_that_is_no_model_is_refused(game, tmp_path, capsys):
    other = tmp_path / "rook.fbx"
    other.write_bytes(b"x")
    for file in (other, tmp_path / "gone.glb"):
        assert artgen.main(arguments(file, game, "--dry-run")) == artgen.EXIT_USAGE
    refusing = stand_in(tmp_path, REFUSES)
    rook = tmp_path / "rook.glb"
    rook.write_bytes(b"")
    assert artgen.main(arguments(rook, game, "--exe", str(refusing))) == artgen.EXIT_USAGE
    assert "the file is empty" in capsys.readouterr().err
    assert not (game / "artgen").exists()


def test_taking_a_file_in_needs_the_editor(game, model, capsys):
    assert artgen.main(arguments(model, game)) == artgen.EXIT_USAGE
    assert "--exe" in capsys.readouterr().err


def test_the_staged_file_carries_its_attribution_to_the_accept(game, model, tmp_path, monkeypatch, capsys):
    editor = ImportEditor(tmp_path)
    monkeypatch.setattr(artgen_import, "launch_editor", lambda exe, root: contextlib.nullcontext(editor))
    monkeypatch.setattr(artgen.artgen_model, "engine_program", lambda explicit=None: None)
    assert artgen.main(arguments(model, game, "--exe", "editor")) == artgen.EXIT_OK, capsys.readouterr().err

    staged = game / artgen_stock.STAGE_FOLDER / "zz_stock_rook.glb"
    assert staged.read_bytes() == model.read_bytes()
    record = json.loads(staged.with_name("zz_stock_rook.artgen.json").read_text(encoding="utf-8"))
    assert record["attribution"] == {key: FIELDS[key] for key in artgen_stock.FIELDS}
    assert editor.runs[0]["variants"][0]["kind"] == "model"
    assert [params for _, params, _ in editor.accepts] == [{"seed": 0, "name": "zz_stock_rook"}]


def test_the_editors_row_is_one_the_release_bundle_takes(model, tmp_path, capsys):
    exe = debug_stress_executable()
    if exe is None:
        pytest.skip("no Debug BagiStress build")
    notices = STRESS / artgen_stock.NOTICES_FILE
    staged = STRESS / artgen_stock.STAGE_FOLDER / "zz_stock_rook.glb"
    with headless_check.accepting_into(STRESS), contextlib.ExitStack() as cleanup:
        cleanup.callback(staged.unlink, missing_ok=True)
        cleanup.callback(staged.with_name("zz_stock_rook.artgen.json").unlink, missing_ok=True)
        code = artgen.main(arguments(model, STRESS, "--exe", str(exe), "--replace"))
        captured = capsys.readouterr()
        if code == artgen.EXIT_USAGE and "has no editor" in captured.err:
            pytest.skip("this build has no editor")
        assert code == artgen.EXIT_OK, captured.err
        assert (STRESS / headless_check.SPRITES_FOLDER / "zz_stock_rook.glb").read_bytes() == model.read_bytes()
        assert "Old rook" in notices.read_text(encoding="utf-8")

        bundle = tmp_path / "bundle.txt"
        subprocess.run([sys.executable, str(BUNDLE), "build", "--root", str(ENGINE_ROOT), "--out", str(bundle), "--game-notices", str(notices)],
                       check=True, capture_output=True)
        text = bundle.read_text(encoding="utf-8")
        assert "Old rook" in text and "assets/artgen/zz_stock_rook.glb" in text and "CC BY 4.0" in text
