"""The live link of a `.blend` to a model of a game (model3d/blender_publish.py and blender_live.py). The path rules and the publish
run with a stand-in engine program; what needs Blender runs a headless one and is skipped without it, the engine's own verdict is
skipped without a Debug BagiStress."""

import hashlib
import json
import os
import subprocess
import sys
from pathlib import Path

import pytest

ARTGEN_DIR = Path(__file__).resolve().parents[1]
MODEL3D = ARTGEN_DIR / "model3d"
sys.path.insert(0, str(ARTGEN_DIR))
sys.path.insert(0, str(MODEL3D))

import artgen_blender  # noqa: E402
import artgen_setup  # noqa: E402
import blender_publish  # noqa: E402
import comfyui_check  # noqa: E402
from glb_reader import Glb  # noqa: E402
from test_artgen_headless import debug_stress_executable  # noqa: E402
from test_artgen_model import READS, REFUSES, stand_in  # noqa: E402

RUN_LIMIT_S = 300
RESULT_PREFIX = "LIVE_TEST "
TARGET = "assets/models/crate.glb"
RECORD = "assets/models/crate.blendsource.json"
OLD = b"the old model"
NEW = b"the new model"
BLENDER = artgen_blender.find_blender()
needs_blender = pytest.mark.skipif(BLENDER is None, reason="no Blender found")


def make_game(folder):
    """A game that holds a model already."""
    root = folder / "game"
    (root / "assets" / "models").mkdir(parents=True)
    (root / TARGET).write_bytes(OLD)
    return root


def write_settings(**settings):
    Path(comfyui_check.LOCAL_SETTINGS).write_text(json.dumps(settings), encoding="utf-8")


def read_settings():
    return json.loads(Path(comfyui_check.LOCAL_SETTINGS).read_text(encoding="utf-8"))


def files_of(root):
    return sorted(path.relative_to(root).as_posix() for path in root.rglob("*") if path.is_file())


def sha256(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


@pytest.mark.parametrize(
    "target",
    [
        "models/crate.glb",
        "assets",
        "/assets/crate.glb",
        "assets/../crate.glb",
        "assets//crate.glb",
        "assets\\crate.glb",
        "C:/assets/crate.glb",
        "assets/crate.gltf",
        "assets/.glb",
    ],
)
def test_a_target_is_a_glb_under_the_assets(target):
    with pytest.raises(blender_publish.PublishError):
        blender_publish.check_target(target)


@pytest.mark.skipif(os.name == "nt", reason="a symbolic link needs a right on Windows")
def test_a_link_does_not_lead_the_target_out_of_the_game(tmp_path):
    root = make_game(tmp_path)
    outside = tmp_path / "outside"
    outside.mkdir()
    (root / "assets" / "elsewhere").symlink_to(outside, target_is_directory=True)
    (root / "assets" / "notes.glb").symlink_to(root / "assets" / "notes.txt")
    for target in ("assets/elsewhere/crate.glb", "assets/notes.glb"):
        with pytest.raises(blender_publish.PublishError):
            blender_publish.resolve_target(root, target)
    assert blender_publish.resolve_target(root, TARGET) == (root / TARGET).resolve()


def test_a_chosen_file_names_its_game_and_virtual_path(tmp_path):
    root = make_game(tmp_path)
    assert blender_publish.split_model_path(root / TARGET) == (root, TARGET)
    with pytest.raises(blender_publish.PublishError):
        blender_publish.split_model_path(tmp_path / "crate.glb")


def test_the_machine_map_and_the_other_settings_keep_each_other(tmp_path):
    root = make_game(tmp_path)
    write_settings(engineProgram="build/Game")
    assert blender_publish.remember_app_root(root) == "game"
    artgen_setup.remember_root(tmp_path / "ComfyUI")
    assert read_settings()["engineProgram"] == "build/Game"
    assert blender_publish.app_root("game") == root.resolve()
    with pytest.raises(blender_publish.PublishError):
        blender_publish.app_root("another")


def test_settings_that_cannot_be_read_are_not_overwritten(tmp_path):
    Path(comfyui_check.LOCAL_SETTINGS).write_text("{ broken", encoding="utf-8")
    with pytest.raises(blender_publish.PublishError):
        blender_publish.remember_app_root(make_game(tmp_path))
    assert Path(comfyui_check.LOCAL_SETTINGS).read_text(encoding="utf-8") == "{ broken"


def exported_file(folder):
    path = folder / "export.glb"
    path.write_bytes(NEW)
    return path


def test_a_file_the_engine_reads_replaces_the_model(tmp_path):
    root = make_game(tmp_path)
    write_settings(engineProgram=str(stand_in(tmp_path, 'print(\'{"ok": true, "triangles": 4, "warnings": ["a warning"]}\')')))
    result = blender_publish.publish(exported_file(tmp_path), root, TARGET)
    assert result["ok"] is True and result["warnings"] == ["a warning"]
    assert (root / TARGET).read_bytes() == NEW
    assert files_of(root) == [TARGET]


@pytest.mark.parametrize(
    "body, said",
    [
        (REFUSES, "the file is empty"),
        ("print('a game that starts')", "gave no verdict"),
        ('print(\'{"ok": true, "triangles": 0, "warnings": []}\')', "no triangle"),
        (None, "engineProgram"),
    ],
)
def test_without_a_good_verdict_the_old_model_stays(tmp_path, body, said):
    root = make_game(tmp_path)
    if body is not None:
        write_settings(engineProgram=str(stand_in(tmp_path, body)))
    result = blender_publish.publish(exported_file(tmp_path), root, TARGET)
    assert result["ok"] is False and said in result["error"]
    assert (root / TARGET).read_bytes() == OLD
    assert files_of(root) == [TARGET]


# What runs inside Blender before the steps of a test: the module by its path, as a Blender MCP session loads it, and the settings of
# the test in place of the checkout's local.json
PRELUDE = """
import importlib.util, json, sys
from pathlib import Path
import bpy

sys.path.insert(0, {artgen!r})
import comfyui_check

comfyui_check.LOCAL_SETTINGS = Path({settings!r})
spec = importlib.util.spec_from_file_location("blender_live", {script!r})
live = importlib.util.module_from_spec(spec)
spec.loader.exec_module(live)


def say(**values):
    print({prefix!r} + json.dumps(values), flush=True)


def cube(name, collection=None, location=(0, 0, 0)):
    bpy.ops.mesh.primitive_cube_add(location=location)
    obj = bpy.context.active_object
    obj.name = name
    if collection:
        for owner in list(obj.users_collection):
            owner.objects.unlink(obj)
        collection.objects.link(obj)
    return obj


# An empty scene. read_factory_settings() would do it too, and would unregister what a startup script registered
for leftover in list(bpy.data.objects):
    bpy.data.objects.remove(leftover)
"""


def installed_environment(folder):
    """An environment whose Blender has every user folder of its own, so that no test reads or writes the person's settings."""
    user = {"BLENDER_USER_RESOURCES": "user", "BLENDER_USER_CONFIG": "config", "BLENDER_USER_SCRIPTS": "scripts"}
    return os.environ | {name: str(folder / sub) for name, sub in user.items()}


def blender_command(folder, installed):
    """(command, options of its run). Factory settings skip the startup scripts of a user, so a run that needs the installed one
    has folders of its own instead."""
    command = [BLENDER, "--background", "--python-exit-code", "1"]
    if installed:
        return command, {"env": installed_environment(folder)}
    return command + ["--factory-startup"], {}


def run_in_blender(folder, steps, installed=False):
    """Runs `steps` in a headless Blender and returns what each `say()` of them gave."""
    script = folder / "steps.py"
    prelude = PRELUDE.format(
        artgen=str(ARTGEN_DIR), settings=str(comfyui_check.LOCAL_SETTINGS), script=str(MODEL3D / "blender_live.py"), prefix=RESULT_PREFIX
    )
    script.write_text(prelude + steps, encoding="utf-8")
    command, options = blender_command(folder, installed)
    run = subprocess.run(command + ["--python", str(script)], capture_output=True, stdin=subprocess.DEVNULL, timeout=RUN_LIMIT_S, check=False, **options)
    output = run.stdout.decode("utf-8", "replace")
    assert run.returncode == 0, output[-1500:] + run.stderr.decode("utf-8", "replace")[-1500:]
    return [json.loads(line[len(RESULT_PREFIX) :]) for line in output.splitlines() if line.startswith(RESULT_PREFIX)]


def state_after_publish(root):
    """Steps that link, save and publish from edit mode, and say what the person had and has."""
    return f"""
cube("Crate")
hidden = cube("Hidden", location=(4, 0, 0))
hidden.hide_set(True)
crate = bpy.data.objects["Crate"]
bpy.context.view_layer.objects.active = crate
crate.select_set(True)
bpy.context.scene.frame_set(7)
bpy.ops.wm.save_as_mainfile(filepath={str(root.parent / "crate.blend")!r})
live.link({str(root)!r}, {TARGET!r})
bpy.ops.object.mode_set(mode="EDIT")
before = [sorted(o.name for o in bpy.context.selected_objects), crate.mode, bpy.context.scene.frame_current]
result = live.publish()
after = [sorted(o.name for o in bpy.context.selected_objects), crate.mode, bpy.context.scene.frame_current]
say(result=result, before=before, after=after, link=live.linked(bpy.context.scene))
"""


@needs_blender
def test_a_linked_scene_publishes_what_is_visible(tmp_path):
    root = make_game(tmp_path)
    write_settings(engineProgram=str(stand_in(tmp_path, READS)), blendRoot=str(tmp_path))
    (said,) = run_in_blender(tmp_path, state_after_publish(root))
    assert said["result"]["ok"] is True, said
    assert said["result"]["warnings"] == []
    assert said["after"] == said["before"] and said["before"][1] == "EDIT"
    assert said["link"] == ["game", TARGET, ""]
    assert [node["name"] for node in Glb(root / TARGET).json["nodes"]] == ["Crate"]
    assert files_of(root) == [RECORD, TARGET]
    assert read_settings()["gameRoots"] == {"game": str(root.resolve())}
    record = json.loads((root / RECORD).read_text(encoding="utf-8"))
    assert record["source"]["path"] == "crate.blend" and record["source"]["sha256"] == sha256(tmp_path / "crate.blend")
    assert record["model"]["sha256"] == sha256(root / TARGET)
    assert record["export"]["arguments"]["export_format"] == "GLB" and "filepath" not in record["export"]["arguments"]
    assert record["unsaved"] is False


@needs_blender
def test_a_linked_collection_alone_is_published_and_the_budget_is_a_warning(tmp_path):
    root = make_game(tmp_path)
    write_settings(engineProgram=str(stand_in(tmp_path, 'print(\'{"ok": true, "triangles": 90000000, "warnings": []}\')')))
    said = run_in_blender(
        tmp_path,
        f"""
model = bpy.data.collections.new("Model")
bpy.context.scene.collection.children.link(model)
part = cube("Part", model)
part.hide_set(True)
cube("Scenery", location=(4, 0, 0))
material = bpy.data.materials.new("Big")
node = material.node_tree.nodes.new("ShaderNodeTexImage")
node.image = bpy.data.images.new("big", 4096, 4)
part.data.materials.append(material)
live.link({str(root)!r}, {TARGET!r}, "Model")
say(result=live.publish())
bpy.data.collections.remove(model)
say(result=live.publish())
""",
    )
    published, gone = (answer["result"] for answer in said)
    assert published["ok"] is True, published
    assert len(published["warnings"]) == 3 and "triangles" in published["warnings"][0] and "'big'" in published["warnings"][1]
    assert "never saved" in published["warnings"][2]
    assert [node["name"] for node in Glb(root / TARGET).json["nodes"]] == ["Part"]
    assert gone["ok"] is False and "'Model'" in gone["error"]


@needs_blender
def test_the_engine_reads_what_a_scene_publishes(tmp_path):
    exe = debug_stress_executable()
    if exe is None:
        pytest.skip("no Debug BagiStress build")
    root = make_game(tmp_path)
    write_settings(engineProgram=str(exe), blendRoot=str(tmp_path))
    (said,) = run_in_blender(tmp_path, state_after_publish(root))
    assert said["result"]["ok"] is True, said
    assert said["result"]["metrics"]["triangles"] == 12
    assert said["result"]["warnings"] == []


def install(folder, argument):
    command, options = blender_command(folder, installed=True)
    command += ["--python", str(MODEL3D / "blender_live.py"), "--", argument]
    run = subprocess.run(command, capture_output=True, stdin=subprocess.DEVNULL, timeout=RUN_LIMIT_S, check=False, **options)
    assert run.returncode == 0, run.stderr.decode("utf-8", "replace")[-1500:]
    return run.stdout.decode("utf-8", "replace")


# The installed module is the one Blender loaded at its start, not the copy the prelude loads
INSTALLED = """
import comfyui_check
installed = sys.modules.get("bagi_blender_live")
"""


@needs_blender
def test_an_installed_blender_has_the_operators_until_uninstalled(tmp_path):
    install(tmp_path, "--install")
    stub = tmp_path / "scripts" / "startup" / "bagi_live_startup.py"
    assert stub.is_file()
    steps = INSTALLED + """
say(installed=installed is not None, operators=sorted(dir(bpy.ops.bagi)), live=getattr(bpy.context.scene, "bagi_live", None))
"""
    (said,) = run_in_blender(tmp_path, steps, installed=True)
    assert said == {"installed": True, "operators": ["export", "link", "unlink"], "live": False}

    assert str(stub) in install(tmp_path, "--uninstall")
    assert not stub.exists()
    (said,) = run_in_blender(tmp_path, steps, installed=True)
    assert said == {"installed": False, "operators": [], "live": None}


@needs_blender
def test_a_save_publishes_only_when_turned_on_and_is_never_stopped(tmp_path):
    root = make_game(tmp_path)
    write_settings(engineProgram=str(stand_in(tmp_path, READS)))
    install(tmp_path, "--install")
    blend = tmp_path / "crate.blend"
    refusing = tmp_path / "refusing"
    refusing.mkdir()
    steps = INSTALLED + f"""
import hashlib
from pathlib import Path
target = Path({str(root / TARGET)!r})
blend = Path({str(blend)!r})
record = Path({str(root / RECORD)!r})


def save(step):
    before = blend.stat().st_mtime_ns if blend.exists() else 0
    bpy.ops.wm.save_as_mainfile(filepath=str(blend))
    say(step=step, published=target.read_bytes() != {OLD!r}, saved=blend.stat().st_mtime_ns != before, dirty=bpy.data.is_dirty)


def say_record():
    held = json.loads(record.read_text(encoding="utf-8")) if record.exists() else None
    say(record=held and [held["source"]["path"], held["source"]["sha256"], held["unsaved"]], blend=hashlib.sha256(blend.read_bytes()).hexdigest())


cube("Crate")
bpy.ops.bagi.link(filepath=str(target))
save("off")
comfyui_check.LOCAL_SETTINGS.write_text(json.dumps({{"engineProgram": {str(stand_in(refusing, REFUSES))!r},
                                                     "gameRoots": {{"game": {str(root)!r}}}}}))
bpy.context.scene.bagi_live = True
save("refused")
say_record()
comfyui_check.LOCAL_SETTINGS.write_text(json.dumps({{"engineProgram": {str(stand_in(tmp_path, READS))!r},
                                                     "gameRoots": {{"game": {str(root)!r}}}, "blendRoot": {str(tmp_path)!r}}}))
# Blender's flag of unsaved changes is up from here on, inside save_post too: background Blender never takes it down
bpy.ops.ed.undo_push()
save("on")
say_record()
# A copy saved elsewhere publishes this file, which is as unsaved as before
bpy.ops.wm.save_as_mainfile(filepath={str(tmp_path / "copy.blend")!r}, copy=True)
say_record()
bpy.ops.wm.open_mainfile(filepath=str(blend))
say(step="reopened", live=bpy.context.scene.bagi_live)
bpy.ops.bagi.unlink()
target.write_bytes({OLD!r})
save("unlinked")
"""
    said = run_in_blender(tmp_path, steps, installed=True)
    off, refused, none, on, saved_record, copy_record, reopened, unlinked = said
    assert off == {"step": "off", "published": False, "saved": True, "dirty": False}
    assert refused == {"step": "refused", "published": False, "saved": True, "dirty": False}
    assert none["record"] is None
    assert on == {"step": "on", "published": True, "saved": True, "dirty": True}
    assert saved_record["record"] == ["crate.blend", saved_record["blend"], False]
    assert copy_record["record"] == ["crate.blend", copy_record["blend"], True]
    assert reopened["live"] is True
    assert unlinked["published"] is False
    assert files_of(root) == [RECORD, TARGET]
