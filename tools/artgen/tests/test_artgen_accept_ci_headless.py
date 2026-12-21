"""`artgen.py accept --ci-run` in a real headless editor (the Debug BagiStress): picks made by `ci_generate.py` on the fake generator
(a model's with a stand-in Blender), laid out by a fake `bagi-ci`, go through the editor's own Accept into the stress game's
`assets/artgen` and library.

Skipped when that build is missing or has no editor. The game's folders are given back after each case (`accepting_into`)."""

import json
import re
import subprocess
import sys
from pathlib import Path

import pytest

ARTGEN_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ARTGEN_DIR))
sys.path.insert(0, str(ARTGEN_DIR.parent / "control"))

import artgen  # noqa: E402
import artgen_picks  # noqa: E402
import artgen_service  # noqa: E402
import fake_bagi_ci  # noqa: E402
import headless_check  # noqa: E402
from test_artgen_headless import debug_stress_executable  # noqa: E402

SUBJECT = "white knight"
STRESS = headless_check.STRESS_GAME_ROOT


def tree_status():
    result = subprocess.run(["git", "-C", str(STRESS), "status", "--porcelain", "--", str(STRESS)], capture_output=True, text=True, check=True)
    return result.stdout


@pytest.fixture
def source(request, tmp_path, monkeypatch):
    """What the person marked: two sprites, or with the parameter "model" the picture of one model."""
    if getattr(request, "param", None) == "model":
        return fake_bagi_ci.make_model_source(tmp_path / "source", monkeypatch, [("chair", "a wooden chair")])
    return fake_bagi_ci.make_source(tmp_path / "source", [("sprite", SUBJECT, 2, 10)])


@pytest.fixture
def accept(monkeypatch, tmp_path, capsys, source):
    """`run(*flags)` is `artgen.py accept --ci-run 7` on the picks of `source` in the stress game: `(exit code, standard output)`.
    The game's folders are given back when the case ends, and that is checked."""
    exe = debug_stress_executable()
    if exe is None:
        pytest.skip("no Debug BagiStress build")
    monkeypatch.setenv(fake_bagi_ci.SOURCE_VARIABLE, str(source))
    monkeypatch.setattr(artgen_picks, "BAGI_CI_COMMAND", fake_bagi_ci.command(tmp_path))
    before = tree_status()

    def run(*flags):
        capsys.readouterr()
        code = artgen.main(["accept", "--ci-run", "7", "--game-root", str(STRESS), "--exe", str(exe), "--into", str(tmp_path / "into"), *flags])
        captured = capsys.readouterr()
        if code == artgen.EXIT_USAGE and "has no editor" in captured.err:
            pytest.skip("this build has no editor")
        return code, captured.out

    with headless_check.accepting_into(STRESS):
        yield run
    assert tree_status() == before, "the stress game's folders were not given back"


def check_sprites(names):
    library = (STRESS / headless_check.LIBRARY_FILE).read_text(encoding="utf-8")
    for name in names:
        png = STRESS / headless_check.SPRITES_FOLDER / f"{name}.png"
        record = STRESS / headless_check.SPRITES_FOLDER / f"{name}.artgen.json"
        assert png.is_file() and png.stat().st_size > 0, f"no picture for {name}"
        assert record.is_file() and record.stat().st_size > 0, f"no provenance for {name}"
        assert re.search(rf'<sprite\s+name="{re.escape(name)}"', library), f"{name} is not in the library"


def test_the_picks_are_accepted_under_the_given_names(accept):
    code, output = accept("--name", "zz_ci_a,zz_ci_b")
    assert code == artgen.EXIT_OK, output
    assert "2 accepted" in output
    check_sprites(["zz_ci_a", "zz_ci_b"])


def test_the_picks_are_accepted_under_derived_names(accept):
    code, output = accept()
    assert code == artgen.EXIT_OK, output
    stem = artgen_service.slug(SUBJECT)
    check_sprites([f"{stem}_1", f"{stem}_2"])


@pytest.mark.parametrize("source", ["model"], indirect=True)
def test_a_marked_picture_of_a_model_puts_the_model_into_the_game(accept):
    code, output = accept("--name", "zz_ci_chair")
    assert code == artgen.EXIT_OK, output
    assert "accepted zz_ci_chair: " in output and "triangles" in output
    model = STRESS / headless_check.SPRITES_FOLDER / "zz_ci_chair.glb"
    record = json.loads(model.with_suffix(".artgen.json").read_text(encoding="utf-8"))
    assert model.read_bytes()[:4] == b"glTF" and record["subject"] == "a wooden chair" and record["kind"] == "model"
