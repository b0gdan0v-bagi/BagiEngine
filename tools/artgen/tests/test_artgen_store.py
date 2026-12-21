"""The CI's model store (artgen_store.py) and what a run hands on of a folder of it (artgen_ci_models.py), with a stand-in
Blender."""

import json
import subprocess
import sys
from pathlib import Path

import pytest

ARTGEN_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ARTGEN_DIR))

import artgen_ci  # noqa: E402
import artgen_ci_models  # noqa: E402
import artgen_store  # noqa: E402
import fake_blender  # noqa: E402


def git(folder, *args):
    subprocess.run(["git", "-C", str(folder), "-c", "user.name=t", "-c", "user.email=t@t", *args], check=True, capture_output=True)


def test_the_store_is_in_the_runners_home(tmp_path, monkeypatch):
    monkeypatch.setenv("BAGI_CI_HOME", str(tmp_path))
    assert artgen_store.root() == tmp_path / "artgen"
    assert artgen_store.root({}) == Path.home() / ".bagi-ci" / "artgen"


def test_a_worktree_is_named_after_its_main_checkout(tmp_path):
    main = tmp_path / "My Game"
    main.mkdir()
    git(main, "init", "-q")
    git(main, "commit", "-q", "--allow-empty", "-m", "first")
    tree = tmp_path / "trees" / "7"
    git(main, "worktree", "add", "-q", "--detach", str(tree))
    assert artgen_store.game_name(tree) == artgen_store.game_name(main) == "My_Game"


@pytest.mark.parametrize("folder, name", [("Chess-2.0", "Chess-2.0"), ("Шах mat", "____mat"), ("Inbox", "Inbox_")])
def test_a_folder_outside_git_names_the_game_itself(tmp_path, folder, name):
    (tmp_path / folder).mkdir()
    assert artgen_store.game_name(tmp_path / folder) == name


def test_a_second_run_of_one_number_leaves_the_first_alone(tmp_path):
    environ = {"BAGI_CI_HOME": str(tmp_path / "home"), "CI_RUN_ID": "7"}
    first = artgen_store.new_run_folder(tmp_path / "game", environ)
    assert first == tmp_path / "home" / "artgen" / "game" / "7"
    assert artgen_store.new_run_folder(tmp_path / "game", environ) == first  # it holds nothing yet
    (first / "a.glb").write_bytes(b"kept")
    second = artgen_store.new_run_folder(tmp_path / "game", environ)
    (second / "b.glb").write_bytes(b"kept")
    third = artgen_store.new_run_folder(tmp_path / "game", environ)
    assert (second.name, third.name) == ("7-2", "7-3")
    assert (first / "a.glb").read_bytes() == b"kept"


def test_a_run_without_a_number_is_named_by_its_time(tmp_path):
    folder = artgen_store.new_run_folder(tmp_path / "game", {"BAGI_CI_HOME": str(tmp_path / "home")})
    assert folder.name.startswith("local-")


# --- what a run hands on


@pytest.fixture
def stored(tmp_path):
    """A run folder of the store with two models, one in a subfolder, and the raw file of a failed cleanup."""
    folder = artgen_store.new_run_folder(tmp_path / "game", {"BAGI_CI_HOME": str(tmp_path / "home"), "CI_RUN_ID": "3"})
    for name in ("cup_1.glb", "cup_1.raw.glb", "set/lamp_2.glb"):
        path = folder / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(b"glb of " + name.encode())
    (folder / "cup_1.artgen.json").write_text('{"seed": 1, "kind": "model"}', encoding="utf-8")
    return folder


def hand_on(stored, tmp_path, **behaviour):
    blender = fake_blender.install(tmp_path / "blender", **behaviour)
    pictures = tmp_path / "out" / "ci"
    told, scene = [], []
    answer = artgen_ci_models.hand_on(stored, pictures, blender.program, told.append, scene.append)
    return answer, pictures


def names_of(folder):
    return sorted(path.relative_to(folder).as_posix() for path in folder.rglob("*") if path.is_file())


def test_the_folders_beside_the_pictures_are_the_pipelines(tmp_path):
    pictures = tmp_path / artgen_ci.CI_OUT
    assert artgen_ci_models.scene_folder(pictures) == tmp_path / artgen_ci.CI_SCENE_OUT
    assert artgen_ci_models.models_folder(pictures) == tmp_path / artgen_ci.CI_MODELS_OUT


def test_the_three_folders_of_a_run(stored, tmp_path):
    answer, pictures = hand_on(stored, tmp_path)
    assert answer["error"] is None and answer["failed"] == [] and len(answer["made"]) == 2
    assert names_of(pictures) == ["cup_1.artgen.json", "cup_1.png", "set/lamp_2.artgen.json", "set/lamp_2.png"]
    assert names_of(artgen_ci_models.scene_folder(pictures)) == ["models.blend"]
    assert names_of(artgen_ci_models.models_folder(pictures)) == ["cup_1.artgen.json", "cup_1.glb", "set/lamp_2.glb"]
    records = {name: json.loads((pictures / f"{name}.artgen.json").read_text(encoding="utf-8")) for name in ("cup_1", "set/lamp_2")}
    assert records["cup_1"]["modelFile"]["path"] == "game/3/cup_1.glb"
    assert records["set/lamp_2"]["modelFile"]["path"] == "game/3/set/lamp_2.glb"
    assert records["cup_1"]["seed"] == 1


def test_a_scene_that_cannot_be_made_keeps_the_pictures(stored, tmp_path, capsys):
    answer, pictures = hand_on(stored, tmp_path, scene_error="out of memory")
    assert answer["error"] is None and len(answer["made"]) == 2
    scene = artgen_ci_models.scene_folder(pictures)
    assert names_of(scene) == ["none.txt"]
    assert "out of memory" in (scene / "none.txt").read_text(encoding="utf-8")
    assert "warning: " in capsys.readouterr().err
    assert "cup_1.glb" in names_of(artgen_ci_models.models_folder(pictures))


def test_a_run_with_no_picture_hands_on_nothing(stored, tmp_path):
    answer, pictures = hand_on(stored, tmp_path, bad_views=["cup_1", "lamp_2"])
    assert answer["made"] == [] and "holds no mesh" in answer["error"]
    assert not artgen_ci_models.scene_folder(pictures).exists() and not artgen_ci_models.models_folder(pictures).exists()
