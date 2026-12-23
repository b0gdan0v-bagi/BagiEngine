"""The record of the `.blend` a model came from (model3d/blend_source.py): what it names, when there is none, and the folder of the
.blend files of a machine. No Blender: test_blender_live.py covers that a publish writes it."""

import hashlib
import json
import os
import sys
import unicodedata
from pathlib import Path

import pytest

ARTGEN_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ARTGEN_DIR))
sys.path.insert(0, str(ARTGEN_DIR / "model3d"))

import blend_source  # noqa: E402
import blender_publish  # noqa: E402
import comfyui_check  # noqa: E402

BLEND = b"a blend file"
MODEL = b"a model"
EXPORT = {"blender": "5.3.0", "collection": "", "arguments": {"export_format": "GLB"}}
needs_links = pytest.mark.skipif(os.name == "nt", reason="a symbolic link needs a right on Windows")


def put(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    return path


def write_settings(**settings):
    Path(comfyui_check.LOCAL_SETTINGS).write_text(json.dumps(settings), encoding="utf-8")


def read_record(model):
    return json.loads(blend_source.record_path(model).read_text(encoding="utf-8"))


@pytest.fixture
def places(tmp_path):
    """(the folder of the .blend files, set for this machine; a .blend in it; a model of an app)"""
    root = tmp_path / "drive"
    blend = put(root / "props" / "crate.blend", BLEND)
    blend_source.set_source_root(root)
    return root, blend, put(tmp_path / "game" / "assets" / "crate.glb", MODEL)


def test_the_record_names_the_blend_by_its_path_under_the_root(places):
    root, _, model = places
    # A name as macOS may hand it out, decomposed: the record holds it composed, the same on every system
    name = unicodedata.normalize("NFD", "boîte.blend")
    blend = put(root / "props" / name, BLEND)

    assert blend_source.record(model, str(blend), EXPORT, False) == []

    assert blend_source.record_path(model) == model.parent / "crate.blendsource.json"
    assert read_record(model) == {
        "format": 1,
        "source": {"path": unicodedata.normalize("NFC", "props/boîte.blend"), "sha256": hashlib.sha256(BLEND).hexdigest(),
                   "bytes": len(BLEND)},
        "model": {"sha256": hashlib.sha256(MODEL).hexdigest(), "bytes": len(MODEL)},
        "export": EXPORT,
        "unsaved": False,
    }


def test_the_same_export_gives_the_same_bytes_and_no_path_of_the_machine(places, tmp_path):
    _, blend, model = places
    blend_source.record(model, str(blend), EXPORT, False)
    first = blend_source.record_path(model).read_bytes()
    blend_source.record(model, str(blend), EXPORT, False)

    assert blend_source.record_path(model).read_bytes() == first
    assert first.endswith(b"\n")
    assert str(tmp_path).encode() not in first and tmp_path.name.encode() not in first
    assert sorted(path.name for path in model.parent.iterdir()) == ["crate.blendsource.json", "crate.glb"]


@needs_links
def test_a_linked_folder_is_under_the_root_both_ways(places, tmp_path):
    root, blend, model = places
    link = tmp_path / "link"
    link.symlink_to(root, target_is_directory=True)

    # The root as written is a link, the .blend is named by the real folder, and the other way round
    for configured, written in ((link, blend), (root, link / "props" / "crate.blend")):
        blend_source.set_source_root(configured)
        assert blend_source.record(model, str(written), EXPORT, False) == []
        assert read_record(model)["source"]["path"] == "props/crate.blend"


def test_unsaved_changes_are_said_and_the_file_on_disk_is_recorded(places):
    _, blend, model = places
    (warning,) = blend_source.record(model, str(blend), EXPORT, True)
    assert "unsaved changes" in warning
    assert read_record(model)["unsaved"] is True
    assert read_record(model)["source"]["sha256"] == hashlib.sha256(BLEND).hexdigest()


@pytest.mark.parametrize(
    "case, said",
    [
        ("never saved", "never saved"),
        ("no root", "source --root"),
        ("root gone", "is not there"),
        ("outside", "not under"),
        ("unreadable settings", "cannot be read"),
        ("no such blend", "crate.blend"),
    ],
)
def test_without_a_record_one_warning_says_why_and_an_earlier_one_stays(places, tmp_path, case, said):
    _, blend, model = places
    earlier = put(blend_source.record_path(model), b"an earlier record")
    if case == "never saved":
        blend = ""
    elif case == "no root":
        write_settings()
    elif case == "root gone":
        write_settings(blendRoot=str(tmp_path / "gone"))
    elif case == "outside":
        blend = put(tmp_path / "elsewhere" / "crate.blend", BLEND)
    elif case == "unreadable settings":
        Path(comfyui_check.LOCAL_SETTINGS).write_text("{ broken", encoding="utf-8")
    else:
        blend.unlink()

    (warning,) = blend_source.record(model, str(blend), EXPORT, True)

    assert said in warning
    assert earlier.read_bytes() == b"an earlier record"


@pytest.mark.skipif(os.name == "nt", reason="Windows takes no such name")
@pytest.mark.parametrize("name", ["a:b.blend", "a\\b.blend", "crate.blend1"])
def test_a_path_another_system_would_read_differently_is_not_recorded(places, name):
    root, _, model = places
    (warning,) = blend_source.record(model, str(put(root / name, BLEND)), EXPORT, False)
    assert "safe" in warning
    assert not blend_source.record_path(model).exists()


def test_a_record_that_cannot_be_written_is_a_warning(places):
    _, blend, model = places
    blend_source.record_path(model).mkdir()
    (warning,) = blend_source.record(model, str(blend), EXPORT, False)
    assert "no record" in warning
    assert sorted(path.name for path in model.parent.iterdir()) == ["crate.blendsource.json", "crate.glb"]


def test_setting_the_root_keeps_the_other_settings(tmp_path):
    write_settings(engineProgram="build/Game", gameRoots={"game": "/somewhere"})
    assert blend_source.source_root() is None

    blend_source.set_source_root(tmp_path)

    assert blend_source.source_root() == tmp_path
    settings = json.loads(Path(comfyui_check.LOCAL_SETTINGS).read_text(encoding="utf-8"))
    assert settings == {"engineProgram": "build/Game", "gameRoots": {"game": "/somewhere"}, "blendRoot": str(tmp_path)}


def test_a_root_is_a_folder_and_unreadable_settings_are_not_overwritten(tmp_path):
    with pytest.raises(blender_publish.PublishError):
        blend_source.set_source_root(tmp_path / "gone")
    Path(comfyui_check.LOCAL_SETTINGS).write_text("{ broken", encoding="utf-8")
    with pytest.raises(blender_publish.PublishError):
        blend_source.set_source_root(tmp_path)
    assert Path(comfyui_check.LOCAL_SETTINGS).read_text(encoding="utf-8") == "{ broken"
