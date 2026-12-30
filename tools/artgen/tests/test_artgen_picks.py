"""artgen_picks.py: fetching the picks of a CI run, reading them and giving them names, over a fake `bagi-ci`."""

import json
import os
import sys
from pathlib import Path

import pytest

ARTGEN_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ARTGEN_DIR))

import artgen_picks  # noqa: E402
import artgen_store  # noqa: E402
import fake_bagi_ci  # noqa: E402


@pytest.fixture
def source(tmp_path):
    """Two sprites of one subject, one of another, and a sound: what a run of two pipelines left."""
    return fake_bagi_ci.make_source(tmp_path / "source", [
        ("sprite", "white knight", 2, 10), ("sprite", "black rook", 1, 40), ("sfx", "wood knock", 1, 70)])


@pytest.fixture
def fetched(tmp_path, source, monkeypatch):
    monkeypatch.setenv(fake_bagi_ci.SOURCE_VARIABLE, str(source))
    monkeypatch.setenv(fake_bagi_ci.LOG_VARIABLE, str(tmp_path / "calls.log"))
    folder = tmp_path / "into"
    artgen_picks.fetch(7, folder, fake_bagi_ci.command(tmp_path))
    return folder


def test_fetch_asks_the_program_for_the_run_into_the_folder(fetched, tmp_path):
    assert fake_bagi_ci.read_log(tmp_path / "calls.log") == [["picks", "7", "--into", str(fetched)]]


@pytest.mark.parametrize("code, error", [(1, artgen_picks.PicksIncomplete), (2, artgen_picks.PicksRefused), (3, artgen_picks.PicksRefused)])
def test_fetch_maps_the_exit_codes(tmp_path, monkeypatch, code, error):
    monkeypatch.setenv(fake_bagi_ci.EXIT_VARIABLE, str(code))
    with pytest.raises(error):
        artgen_picks.fetch(3, tmp_path / "into", fake_bagi_ci.command(tmp_path))


def test_fetch_lets_the_programs_output_through(tmp_path, capfd):
    artgen_picks.fetch(3, tmp_path / "into", fake_bagi_ci.command(tmp_path))
    assert "fake bagi-ci: picks 3" in capfd.readouterr().out


def test_a_missing_program_is_a_refusal_naming_it(tmp_path):
    with pytest.raises(artgen_picks.PicksRefused, match="no-such-bagi-ci is not on PATH"):
        artgen_picks.fetch(3, tmp_path / "into", ["no-such-bagi-ci"])


@pytest.mark.parametrize("run", [0, -1, "7", True])
def test_the_run_is_a_positive_number(tmp_path, run):
    with pytest.raises(artgen_picks.PicksRefused, match="number"):
        artgen_picks.fetch(run, tmp_path / "into", fake_bagi_ci.command(tmp_path))


def test_find_reads_the_layout_at_depth_in_path_order(fetched):
    picks = artgen_picks.find(fetched)
    assert [pick.path.relative_to(fetched).as_posix() for pick in picks] == [
        "generate/art/black_rook_40.png", "generate/art/white_knight_10.png", "generate/art/white_knight_11.png", "generate/art/wood_knock_70.flac"]
    rook, knight, _, knock = picks
    assert (rook.subject, rook.seed, rook.preset, rook.kind) == ("black rook", 40, "sprite", artgen_picks.KIND_IMAGE)
    assert knight.provenance_path == knight.path.with_name("white_knight_10.artgen.json")
    assert knight.preset_data == knight.provenance["presetData"] and knight.preset_data["preset"] == 1
    assert (knock.kind, knock.preset) == (artgen_picks.KIND_AUDIO, "sfx")


def test_find_takes_upper_case_suffixes(tmp_path, source):
    for path in source.glob("*.png"):
        path.rename(path.with_suffix(".PNG"))
    assert len(artgen_picks.find(source)) == 4


def test_a_pick_without_provenance_is_named(fetched):
    victim = next(fetched.rglob("white_knight_11.artgen.json"))
    victim.unlink()
    with pytest.raises(artgen_picks.PicksRefused, match=r"white_knight_11\.png.*no provenance: it was not made by tools/artgen"):
        artgen_picks.find(fetched)


@pytest.mark.parametrize("change", [
    {"subject": None}, {"seed": "7"}, {"seed": True}, {"seed": -1}, {"presetData": []}, {"preset": ""}, {"kind": "audio"}])
def test_a_provenance_that_lacks_what_the_import_needs_is_refused(fetched, change):
    path = next(fetched.rglob("black_rook_40.artgen.json"))
    data = json.loads(path.read_text(encoding="utf-8"))
    for key, value in change.items():
        if value is None:
            del data[key]
        else:
            data[key] = value
    path.write_text(json.dumps(data), encoding="utf-8")
    with pytest.raises(artgen_picks.PicksRefused, match=r"black_rook_40\.png"):
        artgen_picks.find(fetched)


def test_a_provenance_that_is_not_an_object_or_not_json_is_refused(fetched):
    path = next(fetched.rglob("black_rook_40.artgen.json"))
    for text in ("[1]", "{ nope"):
        path.write_text(text, encoding="utf-8")
        with pytest.raises(artgen_picks.PicksRefused, match="no provenance"):
            artgen_picks.find(fetched)


def test_a_folder_without_a_pick_is_refused(tmp_path):
    (tmp_path / "empty").mkdir()
    with pytest.raises(artgen_picks.PicksRefused, match="no picked"):
        artgen_picks.find(tmp_path / "empty")


def test_two_subjects_with_one_slug_share_a_stem_and_count_on(tmp_path):
    source = fake_bagi_ci.make_source(tmp_path / "source", [("sprite", "White Knight!", 1, 1), ("sprite", "white knight", 1, 5)])
    picks = artgen_picks.find(source)
    assert [pick.subject for pick in picks] == ["White Knight!", "white knight"]
    assert artgen_picks.derive_names(picks, set()) == ["white_knight_1", "white_knight_2"]


def test_derived_names_skip_library_sprites_and_files_of_assets(tmp_path):
    root = tmp_path / "game"
    (root / "config").mkdir(parents=True)
    (root / "config" / "TextureLibrary.xml").write_text(
        '<TextureLibrary><sprites><sprite name="white_knight_1" texturePath="a.png"/><sprite name="Other"/></sprites></TextureLibrary>',
        encoding="utf-8")
    (root / "assets" / "artgen").mkdir(parents=True)
    (root / "assets" / "artgen" / "White_Knight_2.png").write_bytes(b"x")
    (root / "assets" / "artgen" / "white_knight_3.wav").write_bytes(b"x")
    (root / "assets" / "artgen" / "white_knight_4.artgen.json").write_text("{}", encoding="utf-8")
    taken = artgen_picks.taken_names(root)
    assert taken == {"white_knight_1", "Other", "White_Knight_2", "white_knight_3"}
    source = fake_bagi_ci.make_source(tmp_path / "source", [("sprite", "white knight", 2, 1)])
    # white_knight_1 is a sprite, _2 a file (other case), _3 a clip: the first free is _4
    assert artgen_picks.derive_names(artgen_picks.find(source), taken) == ["white_knight_4", "white_knight_5"]


def test_a_game_without_library_or_assets_has_taken_nothing(tmp_path):
    assert artgen_picks.taken_names(tmp_path) == set()


def test_a_library_that_cannot_be_read_is_a_refusal(tmp_path):
    (tmp_path / "config").mkdir()
    (tmp_path / "config" / "TextureLibrary.xml").write_text("<TextureLibrary>", encoding="utf-8")
    with pytest.raises(artgen_picks.PicksRefused, match="TextureLibrary.xml cannot be read"):
        artgen_picks.taken_names(tmp_path)


def pick_of(name="a", subject="s", listed=None):
    provenance = {"name": listed} if listed else {}
    return artgen_picks.Pick(Path(f"{name}.png"), Path(f"{name}.artgen.json"), provenance, "image", subject, 1, "sprite", {})


def test_a_pick_of_a_listed_object_takes_its_name_first():
    picks = [pick_of("bomb_1", "a round bomb", "bomb"), pick_of("bomb_1", "a round bomb", "bomb"),
             pick_of("plane_1", "a toy plane", "plane"), pick_of("rocket_1", "rocket", "rocket")]
    assert artgen_picks.derive_names(picks, {"plane"}) == ["bomb", "bomb_2", "plane_2", "rocket"]


def test_a_derived_name_is_no_windows_device():
    picks = [pick_of("a", "con"), pick_of("b", "a vase", "aux"), pick_of("c", "a vase", "aux")]
    assert artgen_picks.derive_names(picks, set()) == ["con_1", "aux_1", "aux_2"]


def test_a_stem_too_long_for_its_number_is_cut(monkeypatch):
    monkeypatch.setattr(artgen_picks.artgen_service, "slug", lambda text: "s" * 70)
    names = artgen_picks.derive_names([pick_of()] * 12, set())
    assert all(len(name) == artgen_picks.MAX_NAME_LENGTH for name in names)
    assert names[0] == "s" * 62 + "_1" and names[-1] == "s" * 61 + "_12" and len(set(names)) == 12


def test_given_names_are_taken_in_order():
    picks = [pick_of("a"), pick_of("b")]
    assert artgen_picks.check_names(["Rook_1", "knight-2"], picks, set()) == ["Rook_1", "knight-2"]


@pytest.mark.parametrize("names, message", [
    (["a"], "2 picks need 2 names, got 1"),
    (["a", "b", "c"], "2 picks need 2 names, got 3"),
    (["a", "b c"], "'b c' is not a name"),
    (["a", "b.png"], "is not a name"),
    (["a", "x" * 65], "is not a name"),
    (["a", ""], "is not a name"),
    (["a", "con"], "'con' is not a name:.*no Windows device name"),
    (["Com1", "b"], "no Windows device name"),
    (["a", "A"], "given twice"),
    (["a", "a"], "given twice"),
])
def test_given_names_that_do_not_fit_are_refused(names, message):
    with pytest.raises(artgen_picks.PicksRefused, match=message):
        artgen_picks.check_names(names, [pick_of("a"), pick_of("b")], set())


def test_a_name_the_game_has_is_refused_unless_replaced():
    picks = [pick_of("a")]
    with pytest.raises(artgen_picks.PicksRefused, match="already in the app.*--replace"):
        artgen_picks.check_names(["Rook"], picks, {"rook"})
    assert artgen_picks.check_names(["Rook"], picks, {"rook"}, replace=True) == ["Rook"]


# Marked pictures of 3D models

@pytest.fixture
def pictures(tmp_path, monkeypatch):
    """What a person marked of a model run: two chairs and a lamp, their models in the store."""
    return fake_bagi_ci.make_model_source(tmp_path / "marked", monkeypatch, [("chair", "a wooden chair"), ("lamp", "a brass lamp")])


def models_of(pictures):
    return pictures.with_name(pictures.name + "-models")


def in_store(name):
    return artgen_store.root() / "marked_game" / "12" / name


def refusal(folder, models=None):
    with pytest.raises(artgen_picks.PicksRefused) as caught:
        artgen_picks.find(folder, models)
    return str(caught.value)


def edit(sidecar, change):
    data = json.loads(sidecar.read_text(encoding="utf-8"))
    change(data)
    sidecar.write_text(json.dumps(data), encoding="utf-8")


def test_a_marked_picture_of_a_model_is_the_model_of_the_store(pictures):
    picks = artgen_picks.find(pictures)
    assert [(pick.path, pick.picture, pick.provenance_path) for pick in picks] == [
        (in_store(f"{stem}.glb"), pictures / f"{stem}.png", pictures / f"{stem}.artgen.json") for stem in ("chair_5", "lamp_6")]
    chair = picks[0]
    assert (chair.kind, chair.subject, chair.seed, chair.preset) == (artgen_picks.KIND_MODEL, "a wooden chair", 5, "toy")
    assert chair.preset_data == chair.provenance["presetData"]
    assert artgen_picks.derive_names(picks, {"chair"}) == ["chair_2", "lamp"]


def test_a_named_folder_of_models_is_searched_by_file_name(pictures, tmp_path, monkeypatch):
    monkeypatch.setenv(artgen_store.HOME_ENV, str(tmp_path / "another machine"))
    deep = tmp_path / "unzipped" / "models" / "sub"
    deep.parent.mkdir(parents=True)
    models_of(pictures).rename(deep)
    assert [pick.path for pick in artgen_picks.find(pictures, tmp_path / "unzipped")] == [deep / "chair_5.glb", deep / "lamp_6.glb"]
    assert "not there" in refusal(pictures)


def test_a_folder_of_models_that_is_not_there_is_refused(pictures, tmp_path):
    assert "no folder of models" in refusal(pictures, tmp_path / "nowhere")


def test_every_missing_and_changed_model_is_named_with_where_it_was_looked_for(pictures, tmp_path):
    in_store("chair_5.glb").unlink()
    in_store("lamp_6.glb").write_bytes(b"another model")
    message = refusal(pictures)
    assert "2 of the picks" in message
    chair, lamp = message.splitlines()[1:]
    assert "chair_5.png" in chair and "is not there" in chair and str(in_store("chair_5.glb")) in chair and "is changed" not in chair
    assert "lamp_6.png" in lamp and "is changed" in lamp and str(in_store("lamp_6.glb")) in lamp and "is not there" not in lamp
    (models_of(pictures) / "chair_5.glb").unlink()
    (models_of(pictures) / "lamp_6.glb").write_bytes(b"another model")
    chair, lamp = refusal(pictures, models_of(pictures)).splitlines()[1:]
    assert f"no file named chair_5.glb under {models_of(pictures)}" in chair and "is changed" in lamp


@pytest.mark.parametrize("key, value", [
    ("path", "marked_game/../marked_game/12/chair_5.glb"), ("path", "/marked_game/12/chair_5.glb"), ("path", "C:/chair_5.glb"),
    ("path", "marked_game\\12\\chair_5.glb"), ("path", "marked_game/12/lamp_6.glb"), ("path", None),
    ("file", "../chair_5.glb"), ("file", "12/chair_5.glb"), ("file", "chair_5.png"), ("file", None), ("sha256", None)])
def test_a_model_file_that_is_no_plain_name_or_path_in_the_store_is_refused(pictures, key, value):
    edit(pictures / "chair_5.artgen.json", lambda data: data["modelFile"].update({key: value}))
    message = refusal(pictures)
    assert "1 of the picks" in message and "chair_5.png" in message and "modelFile" in message


def test_a_path_that_leaves_the_store_through_a_link_is_refused(pictures, tmp_path):
    outside = tmp_path / "outside"
    outside.mkdir()
    (outside / "chair_5.glb").write_bytes(in_store("chair_5.glb").read_bytes())
    link = in_store("linked")
    try:
        if os.name == "nt":
            import _winapi

            _winapi.CreateJunction(str(outside), str(link))
        else:
            os.symlink(outside, link, target_is_directory=True)
    except OSError as error:
        pytest.skip(f"this system makes no link: {error}")
    edit(pictures / "chair_5.artgen.json", lambda data: data["modelFile"].update(path="marked_game/12/linked/chair_5.glb"))
    assert "leads out of the model store" in refusal(pictures)


def test_a_model_without_generation_provenance_is_sent_to_stock(pictures):
    edit(pictures / "chair_5.artgen.json", lambda data: [data.pop(key) for key in list(data) if key != "modelFile"])
    message = refusal(pictures)
    assert "chair_5.png" in message and "no generation provenance" in message
    assert f'artgen.py" stock "{in_store("chair_5.glb")}"' in message
    assert all(flag in message for flag in ("--author", "--source", "--licence"))


def test_a_picture_of_a_model_that_says_it_is_something_else_is_refused(pictures):
    edit(pictures / "chair_5.artgen.json", lambda data: data.update(kind="image"))
    assert "says 'image'" in refusal(pictures)
