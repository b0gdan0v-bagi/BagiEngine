"""ci_pack.py: the zip of the picks of a run of the engine's pipeline, and `accept` of such picks."""

import json
import shutil
import sys
import zipfile
from pathlib import Path

import pytest

ARTGEN_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ARTGEN_DIR))

import artgen  # noqa: E402
import artgen_picks  # noqa: E402
import artgen_store  # noqa: E402
import ci_generate  # noqa: E402
import ci_pack  # noqa: E402
import fake_bagi_ci  # noqa: E402


@pytest.fixture
def server(tmp_path, monkeypatch):
    """`server(folder)` makes `folder` what the person has marked in run 7; before it nothing is marked."""
    monkeypatch.setattr(artgen_picks, "BAGI_CI_COMMAND", fake_bagi_ci.command(tmp_path))
    monkeypatch.delenv(fake_bagi_ci.SOURCE_VARIABLE, raising=False)
    return lambda folder: monkeypatch.setenv(fake_bagi_ci.SOURCE_VARIABLE, str(folder))


@pytest.fixture
def marks(tmp_path, monkeypatch):
    """A sprite and a sound that the engine's pipeline made for match3."""
    monkeypatch.setenv(ci_generate.APP_ENV, "match3")
    listed = tmp_path / "subjects.txt"
    listed.write_text("subjects:\n- gem_red: a red gem\n- pop [sfx]: a gem popping\n", encoding="utf-8")
    assert ci_generate.main(["--app-root", str(tmp_path / "engine"), "--any-app", "--preset", "sprite", "--count", "1", "--seed", "5",
                             "--subject-file", str(listed), "--out", str(tmp_path / "marked"), "--generator", "fake"]) == ci_generate.EXIT_OK
    return tmp_path / "marked"


@pytest.fixture
def models(tmp_path, monkeypatch):
    """The pictures of two models, the models being in this machine's store."""
    return fake_bagi_ci.make_model_source(tmp_path / "modelled", monkeypatch, [("chair", "a chair"), ("lamp", "a lamp")])


def pack(tmp_path):
    out = tmp_path / "job" / "artgen" / "out" / "picked.zip"
    return ci_pack.main(["--run", "7", "--out", str(out)]), out


def contents(out):
    with zipfile.ZipFile(out) as archive:
        return {name: archive.read(name) for name in archive.namelist()}


def stored(tmp_path, name):
    (model,) = artgen_store.root().rglob(f"{name}_*.glb")
    return model


def mark_model_itself(folder, name):
    """A mark on the model, where the page lists models."""
    listed = folder.with_name(folder.name + "-models")
    (model,) = listed.rglob(f"{name}_*.glb")
    (folder / "themselves").mkdir(exist_ok=True)
    for file in (model, model.with_name(model.stem + ".artgen.json")):
        shutil.copyfile(file, folder / "themselves" / file.name)


def test_the_picks_are_packed_under_the_names_accept_would_give(tmp_path, server, marks, capsys):
    server(marks)
    code, out = pack(tmp_path)
    assert code == ci_pack.EXIT_OK
    packed = contents(out)
    assert sorted(packed) == ["gem_red.artgen.json", "gem_red.png", "pop.artgen.json", "pop.flac"]
    (sprite,) = marks.glob("gem_red_*.png")
    assert packed["gem_red.png"] == sprite.read_bytes()
    assert json.loads(packed["pop.artgen.json"])["app"] == "match3"
    assert not [line for line in capsys.readouterr().out.splitlines() if line.startswith("[")]


@pytest.mark.parametrize("themselves", [(), ("chair",)])
def test_a_marked_picture_of_a_model_is_packed_as_the_model_once(tmp_path, server, models, themselves):
    for name in themselves:
        mark_model_itself(models, name)
    server(models)
    code, out = pack(tmp_path)
    assert code == ci_pack.EXIT_OK
    packed = contents(out)
    assert sorted(packed) == ["chair.artgen.json", "chair.glb", "lamp.artgen.json", "lamp.glb"]
    assert packed["chair.glb"] == stored(tmp_path, "chair").read_bytes()


def test_a_model_marked_without_its_picture_is_packed(tmp_path, server, models):
    mark_model_itself(models, "lamp")
    server(models / "themselves")
    code, out = pack(tmp_path)
    assert code == ci_pack.EXIT_OK and sorted(contents(out)) == ["lamp.artgen.json", "lamp.glb"]


def test_a_run_without_a_mark_packs_a_note(tmp_path, server):
    code, out = pack(tmp_path)
    assert code == ci_pack.EXIT_OK and list(contents(out)) == ["none.txt"]


def test_a_changed_model_is_refused(tmp_path, server, models, capsys):
    stored(tmp_path, "lamp").write_bytes(b"another model")
    server(models)
    code, out = pack(tmp_path)
    assert code == ci_pack.EXIT_FAILED and not out.exists()
    assert "is changed" in capsys.readouterr().err


def test_a_download_that_missed_a_file_fails_the_job(tmp_path, server, marks, monkeypatch, capsys):
    server(marks)
    monkeypatch.setenv(fake_bagi_ci.EXIT_VARIABLE, "1")
    code, out = pack(tmp_path)
    assert code == ci_pack.EXIT_FAILED and not out.exists()
    assert "could not take every file" in capsys.readouterr().err


def accept(tmp_path, *flags):
    app = tmp_path / "app"
    app.mkdir(exist_ok=True)
    return artgen.main(["accept", "--ci-run", "7", "--app-root", str(app), "--dry-run", "--into", str(tmp_path / "into"), *flags])


def test_accept_lists_the_picks_of_an_engine_run(tmp_path, server, marks, capsys):
    server(marks)
    assert accept(tmp_path) == artgen.EXIT_OK
    listed = [line.split(" <- ")[0] for line in capsys.readouterr().out.splitlines() if " <- " in line]
    assert listed == ["gem_red", "pop"]


def test_accept_on_another_machine_finds_a_model_in_the_unzipped_archive(tmp_path, server, models, monkeypatch, capsys):
    server(models)
    _, out = pack(tmp_path)
    with zipfile.ZipFile(out) as archive:
        archive.extractall(tmp_path / "unzipped")
    monkeypatch.setenv("BAGI_CI_HOME", str(tmp_path / "another"))
    assert accept(tmp_path) == artgen.EXIT_USAGE
    assert accept(tmp_path, "--models", str(tmp_path / "unzipped")) == artgen.EXIT_OK
    assert "chair <- " in capsys.readouterr().out
