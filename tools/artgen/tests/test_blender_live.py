"""The live link of a `.blend` to a model of a game (model3d/blender_publish.py and blender_live.py). The path rules and the publish
run with a stand-in engine program; what needs Blender runs a headless one and is skipped without it, the engine's own verdict is
skipped without a Debug BagiStress."""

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
    assert blender_publish.remember_game_root(root) == "game"
    artgen_setup.remember_root(tmp_path / "ComfyUI")
    assert read_settings()["engineProgram"] == "build/Game"
    assert blender_publish.game_root("game") == root.resolve()
    with pytest.raises(blender_publish.PublishError):
        blender_publish.game_root("another")


def test_settings_that_cannot_be_read_are_not_overwritten(tmp_path):
    Path(comfyui_check.LOCAL_SETTINGS).write_text("{ broken", encoding="utf-8")
    with pytest.raises(blender_publish.PublishError):
        blender_publish.remember_game_root(make_game(tmp_path))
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


bpy.ops.wm.read_factory_settings(use_empty=True)
"""


def run_in_blender(folder, steps, **options):
    """Runs `steps` in a headless Blender and returns what each `say()` of them gave."""
    script = folder / "steps.py"
    prelude = PRELUDE.format(
        artgen=str(ARTGEN_DIR), settings=str(comfyui_check.LOCAL_SETTINGS), script=str(MODEL3D / "blender_live.py"), prefix=RESULT_PREFIX
    )
    script.write_text(prelude + steps, encoding="utf-8")
    command = [BLENDER, "--background", "--factory-startup", "--python-exit-code", "1", "--python", str(script)]
    run = subprocess.run(command, capture_output=True, stdin=subprocess.DEVNULL, timeout=RUN_LIMIT_S, check=False, **options)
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
    write_settings(engineProgram=str(stand_in(tmp_path, READS)))
    (said,) = run_in_blender(tmp_path, state_after_publish(root))
    assert said["result"]["ok"] is True, said
    assert said["after"] == said["before"] and said["before"][1] == "EDIT"
    assert said["link"] == ["game", TARGET, ""]
    assert [node["name"] for node in Glb(root / TARGET).json["nodes"]] == ["Crate"]
    assert files_of(root) == [TARGET]
    assert read_settings()["gameRoots"] == {"game": str(root.resolve())}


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
    assert len(published["warnings"]) == 2 and "triangles" in published["warnings"][0] and "'big'" in published["warnings"][1]
    assert [node["name"] for node in Glb(root / TARGET).json["nodes"]] == ["Part"]
    assert gone["ok"] is False and "'Model'" in gone["error"]


@needs_blender
def test_the_engine_reads_what_a_scene_publishes(tmp_path):
    exe = debug_stress_executable()
    if exe is None:
        pytest.skip("no Debug BagiStress build")
    root = make_game(tmp_path)
    write_settings(engineProgram=str(exe))
    (said,) = run_in_blender(tmp_path, state_after_publish(root))
    assert said["result"]["ok"] is True, said
    assert said["result"]["metrics"]["triangles"] == 12
    assert said["result"]["warnings"] == []
