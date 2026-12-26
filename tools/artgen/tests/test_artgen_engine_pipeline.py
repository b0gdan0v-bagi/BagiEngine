"""The engine's own `artgen` pipeline: the block in the engine's pipelines.toml with its check, and `ci_generate.py --any-app`."""

import json
import sys
from pathlib import Path

import pytest

ARTGEN_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ARTGEN_DIR))

import artgen  # noqa: E402
import artgen_blender  # noqa: E402
import artgen_ci  # noqa: E402
import artgen_ci_models  # noqa: E402
import artgen_store  # noqa: E402
import ci_generate  # noqa: E402
import fake_blender  # noqa: E402

PIPELINES = ARTGEN_DIR.parents[1] / "pipelines.toml"
APP = "match3"


@pytest.fixture
def checkout(tmp_path, monkeypatch):
    """The engine's checkout of a job of run 7 that orders for APP: nothing of an app is in it."""
    monkeypatch.setenv(artgen_ci.APP_ENV, APP)
    monkeypatch.setenv(artgen_store.RUN_ENV, "7")
    monkeypatch.delenv(ci_generate.SUBJECT_ENV, raising=False)
    root = tmp_path / "engine"
    root.mkdir()
    return root


def order(checkout, preset, text="a red gem", count="1"):
    subject = checkout.parent / "subject.txt"
    subject.write_text(text, encoding="utf-8")
    return ci_generate.main(["--app-root", str(checkout), "--any-app", "--preset", preset, "--count", count, "--generator", "fake",
                             "--seed", "5", "--subject-file", str(subject)])


def out_of(checkout):
    return checkout / "artgen" / "out" / "ci"


def provenance_in(folder):
    return [json.loads(path.read_text(encoding="utf-8")) for path in sorted(folder.glob("*.artgen.json"))]


def assert_no_model_made(checkout):
    """The pipeline declares all three folders, and the CI fails a job that lacks one."""
    for folder in (artgen_ci_models.scene_folder(out_of(checkout)), artgen_ci_models.models_folder(out_of(checkout))):
        assert [path.name for path in folder.iterdir()] == ["none.txt"]


def check_engine(file):
    return artgen.main(["pipeline", "--engine", "--check", str(file)])


def test_the_engines_pipelines_file_holds_the_block(capsys):
    pytest.importorskip("tomllib")
    assert check_engine(PIPELINES) == artgen.EXIT_OK
    assert capsys.readouterr().out == "ok\n"


@pytest.mark.parametrize("old, new, key", [
    ('options = ["icon", "model", "sfx", "sprite"]', 'options = ["icon"]', "pipelines.artgen.params.preset.options"),
    ('env = { ARTGEN_APP = "${params.app}" }\n', "", "pipelines.artgen.jobs.generate.env"),
    ('default = "sprite"', 'default = "sprite"\nextra = 1', "pipelines.artgen.params.preset.extra"),
    ("timeout-minutes = 240", "timeout-minutes = 240.0", "pipelines.artgen.jobs.generate.timeout-minutes"),
])
def test_a_changed_key_fails_the_check_and_is_named(tmp_path, capsys, old, new, key):
    pytest.importorskip("tomllib")
    block = artgen_ci.engine_block()
    assert old in block
    file = tmp_path / "pipelines.toml"
    file.write_text("version = 1\n\n" + block.replace(old, new), encoding="utf-8")
    assert check_engine(file) == artgen.EXIT_FAILED
    assert [line.split(": ")[0] for line in capsys.readouterr().out.splitlines()] == [key]


def test_the_printed_block_is_the_one_checked(tmp_path, capsys):
    pytest.importorskip("tomllib")
    assert artgen.main(["pipeline", "--engine"]) == artgen.EXIT_OK
    file = tmp_path / "pipelines.toml"
    file.write_text(capsys.readouterr().out, encoding="utf-8")
    assert artgen_ci.check_engine(file) == []


@pytest.mark.parametrize("preset, suffix", [("sprite", ".png"), ("sfx", ".flac")])
def test_a_run_for_a_project_takes_the_engines_preset_and_names_the_project(checkout, capsys, preset, suffix):
    assert order(checkout, preset) == ci_generate.EXIT_OK
    out = out_of(checkout)
    assert [path.suffix for path in out.iterdir() if path.suffix != ".json"] == [suffix]
    record = provenance_in(out)[0]
    assert (record["app"], record["presetSource"]) == (APP, "engine")
    assert_no_model_made(checkout)
    assert f"for the app {APP}" in capsys.readouterr().out.splitlines()


def test_a_model_run_keeps_the_models_under_the_projects_name(checkout, tmp_path, monkeypatch):
    stand_in = fake_blender.install(tmp_path / "blender")
    monkeypatch.setattr(artgen_blender, "find_blender", lambda explicit=None: explicit or stand_in.program)
    assert order(checkout, "model") == ci_generate.EXIT_OK
    assert (artgen_store.root() / APP / "7" / "a_red_gem_5.glb").is_file()
    record = provenance_in(out_of(checkout))[0]
    assert record["app"] == APP and record["modelFile"]["path"] == f"{APP}/7/a_red_gem_5.glb"
    assert (artgen_ci_models.models_folder(out_of(checkout)) / "a_red_gem_5.glb").is_file()


@pytest.mark.parametrize("value", [None, "", "inbox", "Inbox", "..", "a/b", "a b", "-x", "x" * 41, "match3\n", "nul", "CON", "com1"])
def test_a_bad_or_missing_project_name_writes_nothing(checkout, monkeypatch, capsys, value):
    if value is None:
        monkeypatch.delenv(artgen_ci.APP_ENV)
    else:
        monkeypatch.setenv(artgen_ci.APP_ENV, value)
    assert order(checkout, "sprite") == ci_generate.EXIT_REFUSED
    assert artgen_ci.APP_ENV in capsys.readouterr().err
    assert not (checkout / "artgen").exists() and not artgen_store.root().exists()


def test_the_checkouts_own_presets_and_sketches_are_not_read(checkout, capsys):
    presets = checkout / "artgen" / "presets"
    presets.mkdir(parents=True)
    (presets / "own.json").write_text(json.dumps({"preset": 1, "workflow": "sdxl_basic", "prompt": "{subject}"}), encoding="utf-8")
    sketches = checkout / "artgen" / "sketches"
    sketches.mkdir()
    (sketches / "gem.png").write_bytes(b"not a picture")
    assert order(checkout, "own") == ci_generate.EXIT_REFUSED
    assert "own" in capsys.readouterr().err
    assert order(checkout, "sprite", "subjects:\n- gem: a red gem") == ci_generate.EXIT_OK
    assert "reference" not in provenance_in(out_of(checkout))[0]
