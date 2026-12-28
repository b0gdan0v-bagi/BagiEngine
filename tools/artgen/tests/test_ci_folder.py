"""ci_folder.py, the CI's run over a folder of the inbox, and the `views` and `scene` subcommands of artgen.py, over a stand-in
Blender."""

import json
import os
import subprocess
import sys
from pathlib import Path

import pytest

ARTGEN_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ARTGEN_DIR))

import artgen  # noqa: E402
import artgen_blender  # noqa: E402
import artgen_ci  # noqa: E402
import artgen_store  # noqa: E402
import ci_folder  # noqa: E402
import ci_generate  # noqa: E402
import fake_blender  # noqa: E402

RECORD = {"kind": "model", "subject": "a rook", "seed": 5}


@pytest.fixture
def game(tmp_path):
    root = tmp_path / "game"
    root.mkdir()
    return root


@pytest.fixture
def blender(tmp_path, monkeypatch):
    """`blender(**behaviour)` puts a stand-in in the place of this machine's Blender."""

    def make(**behaviour):
        made = fake_blender.install(tmp_path / "blender", **behaviour)
        monkeypatch.setattr(artgen_blender, "find_blender", lambda explicit=None: explicit or made.program)
        return made

    return make


def inbox():
    return artgen_store.root() / artgen_store.INBOX


def write_files(folder, *names):
    for name in names:
        path = folder / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(json.dumps(RECORD) if name.endswith(".artgen.json") else name, encoding="utf-8")
    return folder


def files_of(folder):
    return sorted(path.relative_to(folder).as_posix() for path in folder.rglob("*") if path.is_file())


def run(game, name):
    environ = dict(os.environ, **{artgen_ci.FOLDER_ENV: name} if name is not None else {})
    return ci_folder.main(["--app-root", str(game)], environ)


def out_of(game, suffix=""):
    return game / "artgen" / "out" / f"ci{suffix}"


def stores():
    """The run folders of every game."""
    return [run for game in artgen_store.root().glob("*") if game.name != artgen_store.INBOX for run in game.iterdir()]


def nothing_written(game):
    return stores() == [] and not (game / "artgen").exists()


def link_folder(link, target):
    """A junction on Windows, where a symlink needs a right a test cannot ask for; a symlink elsewhere."""
    try:
        if os.name == "nt":
            import _winapi

            _winapi.CreateJunction(str(target), str(link))
        else:
            os.symlink(target, link, target_is_directory=True)
    except OSError as error:
        pytest.skip(f"this system makes no link: {error}")


def test_a_folder_of_the_inbox_is_copied_to_the_store_and_handed_on(game, blender, capsys):
    stand_in = blender()
    source = write_files(inbox() / "batch (1)", "rook.glb", "rook.artgen.json", "rook.raw.glb", "sub/bare.glb", "run.log")
    before = {name: (source / name).read_bytes() for name in files_of(source)}
    assert run(game, "batch (1)") == ci_generate.EXIT_OK

    (store,) = stores()
    assert files_of(store) == ["rook.artgen.json", "rook.glb", "sub/bare.glb"]
    assert files_of(source) == sorted(before) and all((source / name).read_bytes() == data for name, data in before.items())
    assert files_of(out_of(game)) == ["rook.artgen.json", "rook.png", "sub/bare.artgen.json", "sub/bare.png"]
    for name, relative in (("rook", "rook.glb"), ("sub/bare", "sub/bare.glb")):
        record = json.loads((out_of(game) / f"{name}.artgen.json").read_text(encoding="utf-8"))
        assert record["modelFile"]["path"] == f"game/{store.name}/{relative}"
    assert files_of(out_of(game, "-scene")) == ["models.blend"]
    assert files_of(out_of(game, "-models")) == ["rook.artgen.json", "rook.glb", "sub/bare.glb"]
    assert [script for script, _ in stand_in.runs()] == ["blender_views.py", "blender_scene.py"]
    lines = capsys.readouterr().out.splitlines()
    assert [line.split("]")[0] for line in lines if line.startswith("[")] == ["[1/2", "[2/2"]  # the pictures' alone
    assert any(line.startswith("scene: [1/2]") for line in lines)


def test_models_without_a_picture_are_named_at_the_end(game, blender, capsys):
    blender(bad_views=["cup"])
    write_files(inbox() / "batch", "cup.glb", "rook.glb")
    assert run(game, "batch") == ci_generate.EXIT_OK
    assert files_of(out_of(game)) == ["rook.artgen.json", "rook.png"]
    assert files_of(out_of(game, "-models")) == ["cup.glb", "rook.glb"]
    assert capsys.readouterr().err.splitlines()[-1].startswith("warning: no picture of cup: ")


def test_a_folder_without_one_picture_fails_the_run(game, blender, capsys):
    blender(bad_views=["cup"])
    write_files(inbox() / "batch", "cup.glb")
    assert run(game, "batch") == ci_generate.EXIT_FAILED
    assert "no model has a picture" in capsys.readouterr().err


def test_the_step_takes_the_name_from_the_environment(game):
    """The CI's own way in: a process with the variable. No Blender is reached, the folder is not there."""
    done = subprocess.run([sys.executable, str(ARTGEN_DIR / "ci_folder.py"), "--app-root", str(game)],
                          env=dict(os.environ, **{artgen_ci.FOLDER_ENV: "gone"}), capture_output=True, text=True, timeout=120)
    assert done.returncode == ci_generate.EXIT_REFUSED and "there is no folder 'gone'" in done.stderr


@pytest.mark.parametrize("name", [
    None, "", ".", "..", "../batch", "batch/sub", "batch\\sub", "/batch", "C:", "C:batch", "\\\\host\\share", ".hidden", "-batch",
    " batch", "batch ", "batch.", "batch\nx", "пакет", "x" * 101,
])
def test_a_name_that_is_no_plain_folder_name_is_refused(game, blender, capsys, name):
    stand_in = blender()
    write_files(inbox() / "batch", "rook.glb", "sub/cup.glb")
    assert run(game, name) == ci_generate.EXIT_REFUSED
    assert capsys.readouterr().err.startswith("error: ")
    assert stand_in.runs() == [] and nothing_written(game)


@pytest.mark.parametrize("name", ["b", "_", "2026-12-20 (a)+b_c.d", "x" * 100])
def test_a_plain_folder_name_is_taken(name):
    write_files(inbox() / name, "rook.glb")
    assert artgen_store.inbox_folder(name) == (inbox() / name).resolve()


@pytest.mark.parametrize("case, said", [
    ("missing", "there is no folder"),
    ("no-model", "holds no .glb"),
    ("too-many", "more than the 1"),
    ("odd-file", "would not list '_cup.png'"),
    ("odd-folder", "would not list 'чашки'"),
    ("no-blender", "Blender"),
    ("pictures", "not empty"),
    ("scene", "not empty"),
    ("models", "not empty"),
])
def test_a_run_that_cannot_hand_on_is_refused_before_anything(game, blender, monkeypatch, capsys, case, said):
    stand_in = blender()
    models = {"no-model": ("rook.raw.glb",), "too-many": ("cup.glb", "rook.glb"), "odd-file": ("_cup.glb",),
              "odd-folder": ("чашки/cup.glb",)}.get(case, ("rook.glb",))
    if case != "missing":
        write_files(inbox() / "batch", *models)
    if case == "too-many":
        monkeypatch.setattr(artgen_ci, "MAX_PICTURES", 1)
    if case == "no-blender":
        monkeypatch.setattr(artgen_blender, "find_blender", lambda explicit=None: None)
    taken = {"pictures": "", "scene": "-scene", "models": "-models"}.get(case)
    if taken is not None:
        write_files(out_of(game, taken), "old.txt")
    assert run(game, "batch") == ci_generate.EXIT_REFUSED
    assert said in capsys.readouterr().err
    assert stand_in.runs() == [] and stores() == []
    assert taken is not None or not (game / "artgen").exists()


def test_a_folder_that_is_a_link_out_of_the_inbox_is_refused(game, tmp_path, blender, capsys):
    blender()
    outside = write_files(tmp_path / "outside", "rook.glb")
    inbox().mkdir(parents=True)
    link_folder(inbox() / "batch", outside)
    assert run(game, "batch") == ci_generate.EXIT_REFUSED
    assert "leads out of the inbox" in capsys.readouterr().err
    assert nothing_written(game)


def test_a_link_in_the_folder_that_leads_out_is_refused(game, tmp_path, blender, capsys):
    blender()
    source = write_files(inbox() / "batch", "rook.glb")
    link_folder(source / "more", write_files(tmp_path / "outside", "secret.glb"))
    if source / "more" / "secret.glb" not in source.rglob("*.glb"):
        pytest.skip("this Python does not walk into the link, so nothing of it is taken")
    assert run(game, "batch") == ci_generate.EXIT_REFUSED
    assert "leads out of the folder" in capsys.readouterr().err
    assert nothing_written(game)


def test_the_record_of_an_apps_accepted_model_goes_with_it(game, blender):
    blender()
    write_files(inbox() / "batch", "rook.glb", "rook.glb.artgen.json")
    assert run(game, "batch") == ci_generate.EXIT_OK

    (store,) = stores()
    assert files_of(store) == ["rook.artgen.json", "rook.glb"]
    assert files_of(out_of(game, "-models")) == ["rook.artgen.json", "rook.glb"]
    assert json.loads((store / "rook.artgen.json").read_text(encoding="utf-8")) == RECORD


def test_a_provenance_that_is_a_link_out_is_refused(game, tmp_path, blender, capsys):
    blender()
    source = write_files(inbox() / "batch", "rook.glb")
    outside = write_files(tmp_path / "outside", "rook.artgen.json")
    try:
        os.symlink(outside / "rook.artgen.json", source / "rook.artgen.json")
    except OSError as error:
        pytest.skip(f"this system makes no symlink: {error}")
    assert run(game, "batch") == ci_generate.EXIT_REFUSED
    assert "leads out of the folder" in capsys.readouterr().err
    assert nothing_written(game)


def test_the_views_subcommand_is_the_script_of_the_pictures(tmp_path, blender):
    blender()
    source = write_files(tmp_path / "models", "rook.glb")
    assert artgen.main(["views", str(source), "--out", str(tmp_path / "out")]) == 0
    assert files_of(tmp_path / "out") == ["rook.artgen.json", "rook.png"]
    assert artgen.main(["views", str(tmp_path / "none"), "--out", str(tmp_path / "out")]) == 2


def test_the_scene_subcommand_is_the_script_of_the_scene(tmp_path, blender):
    blender()
    source = write_files(tmp_path / "models", "rook.glb")
    assert artgen.main(["scene", str(source), "--out", str(tmp_path / "models.blend")]) == 0
    assert (tmp_path / "models.blend").is_file()
    assert artgen.main(["scene", str(source), "--out", str(tmp_path / "scene.glb")]) == 2
