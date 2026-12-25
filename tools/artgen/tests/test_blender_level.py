"""The export of a level laid out in Blender (model3d/level_layout.py and blender_level.py). The strip of the layout runs without
Blender; what needs one runs a headless one with a stand-in engine program and is skipped without it, the engine's own verdict and
import are skipped without a Debug build."""

import json
import struct
import subprocess
import sys
from pathlib import Path

import pytest

ARTGEN_DIR = Path(__file__).resolve().parents[1]
MODEL3D = ARTGEN_DIR / "model3d"
sys.path.insert(0, str(ARTGEN_DIR))
sys.path.insert(0, str(MODEL3D))
sys.path.insert(0, str(ARTGEN_DIR.parent / "control"))

import artgen_blender  # noqa: E402
import comfyui_check  # noqa: E402
import level_layout  # noqa: E402
from bagi_project import create_project  # noqa: E402
from bagi_session import AppSession, preset_executable  # noqa: E402
from glb_reader import Glb  # noqa: E402
from test_artgen_headless import DEBUG_PRESETS, debug_stress_executable  # noqa: E402
from test_artgen_model import READS, stand_in  # noqa: E402

RUN_LIMIT_S = 300
RESULT_PREFIX = "LEVEL_TEST "
BLENDER = artgen_blender.find_blender()
needs_blender = pytest.mark.skipif(BLENDER is None, reason="no Blender found")
HALF_TURN_ROOT = 0.5**0.5


def glb(document, binary=b""):
    """The bytes of a `.glb` of `document`."""
    text = json.dumps(document).encode("utf-8")
    text += b" " * (-len(text) % 4)
    body = struct.pack("<II", len(text), level_layout.JSON_CHUNK) + text
    if binary:
        body += struct.pack("<II", len(binary), 0x004E4942) + binary
    return struct.pack("<4sII", b"glTF", 2, 12 + len(body)) + body


def read_glb(data, folder):
    path = folder / "read.glb"
    path.write_bytes(data)
    return Glb(path)


def test_a_layout_keeps_places_cameras_and_lights_and_names_the_models(tmp_path):
    lights = {"lights": [{"type": "point"}]}
    exported = {
        "asset": {"version": "2.0"},
        "scene": 0,
        "scenes": [{"nodes": [0, 2]}],
        "nodes": [
            {"name": "WallA", "translation": [1, 0, 0], "children": [1], "mesh": 0, "extras": {"note": "mine"}},
            {"name": "Lamp", "extensions": {"KHR_lights_punctual": {"light": 0}, "EXT_other": {}}},
            {"name": "Cam", "camera": 0, "skin": 0},
        ],
        "cameras": [{"type": "perspective", "perspective": {"yfov": 0.5, "znear": 0.1}}],
        "meshes": [{}],
        "materials": [{}],
        "images": [{}],
        "textures": [{}],
        "samplers": [{}],
        "accessors": [{}],
        "bufferViews": [{}],
        "buffers": [{"byteLength": 4}],
        "animations": [{}],
        "skins": [{}],
        "extensions": {"KHR_lights_punctual": lights, "EXT_other": {}},
        "extensionsUsed": ["KHR_materials_emissive_strength", "KHR_lights_punctual"],
        "extensionsRequired": ["KHR_texture_transform"],
    }
    stripped = read_glb(level_layout.strip_layout(glb(exported, b"\0\0\0\0"), {"WallA": "Wall"}), tmp_path)
    assert stripped.chunks == 1
    assert stripped.json == {
        "asset": {"version": "2.0"},
        "scene": 0,
        "scenes": [{"nodes": [0, 2]}],
        "nodes": [
            {"name": "WallA", "translation": [1, 0, 0], "children": [1], "extras": {"model": "Wall"}},
            {"name": "Lamp", "extensions": {"KHR_lights_punctual": {"light": 0}}},
            {"name": "Cam", "camera": 0},
        ],
        "cameras": exported["cameras"],
        "extensions": {"KHR_lights_punctual": lights},
        "extensionsUsed": ["KHR_lights_punctual"],
    }


def test_a_layout_of_two_nodes_of_one_name_is_refused():
    with pytest.raises(level_layout.LayoutError, match="'Bone'"):
        level_layout.strip_layout(glb({"nodes": [{"name": "Bone"}, {"name": "Bone"}]}), {})


@pytest.mark.parametrize("name", ["", ".hidden", "a/b", "a\\b", "c:", "end.", " space", "tab\there", "con", "Com1.old", "what?"])
def test_a_name_no_file_can_have(name):
    assert level_layout.name_problem(name)


def test_a_name_of_blender_is_a_file_name():
    for name in ("Wall", "Cube.001", "Стена 2", "console"):
        assert level_layout.name_problem(name) is None


# What runs inside Blender before the steps of a test: the module by its path, as a Blender MCP session loads it, and the settings of
# the test in place of the checkout's local.json
PRELUDE = """
import importlib.util, json, math, runpy, sys
from pathlib import Path
import bpy

sys.path.insert(0, {artgen!r})
import comfyui_check

comfyui_check.LOCAL_SETTINGS = Path({settings!r})
SCRIPT = {script!r}
spec = importlib.util.spec_from_file_location("blender_level", SCRIPT)
level = importlib.util.module_from_spec(spec)
spec.loader.exec_module(level)


def say(**values):
    print({prefix!r} + json.dumps(values), flush=True)


def keep(obj, collection):
    for owner in list(obj.users_collection):
        owner.objects.unlink(obj)
    collection.objects.link(obj)


def cube(name, collection=None, location=(0, 0, 0), mesh=None):
    bpy.ops.mesh.primitive_cube_add(location=location)
    obj = bpy.context.active_object
    obj.name = name
    obj.data.name = mesh or name
    if collection:
        keep(obj, collection)
    return obj


def add(name, data=None, location=(0, 0, 0), parent=None):
    obj = bpy.data.objects.new(name, data)
    bpy.context.scene.collection.objects.link(obj)
    obj.location = location
    obj.parent = parent
    return obj


def library(name, offset):
    collection = bpy.data.collections.new(name)
    bpy.context.scene.collection.children.link(collection)
    cube(name + "Part", collection, offset)
    collection.instance_offset = offset
    bpy.context.view_layer.layer_collection.children[name].exclude = True
    return collection


def place(name, collection, location):
    obj = add(name, location=location)
    obj.instance_type = "COLLECTION"
    obj.instance_collection = collection
    return obj


for leftover in list(bpy.data.objects):
    bpy.data.objects.remove(leftover)
"""

# Two places of one collection, whose parts lie off the origin, one mesh under a group, the lights and a camera
HALL = """
wall = library("Wall", (1, 2, 3))
first = place("WallA", wall, (5, 0, 0))
second = place("WallB", wall, (0, 5, 0))
second.rotation_euler = (0, 0, math.radians(90))
second.scale = (2, 2, 2)
add("Sign", location=(0, 0, 1), parent=first)
shelf = add("Shelf", location=(0, 0, 1))
crate = cube("Crate", location=(2, 0, 0))
crate.parent = shelf
crate.modifiers.new("Shell", "SOLIDIFY")
sun = add("Sun", bpy.data.lights.new("Sun", "SUN"))
sun.data.energy = 1.0
sun.rotation_euler = (math.radians(30), 0, 0)
add("Lamp", bpy.data.lights.new("Lamp", "POINT"), (0, 0, 3))
camera = add("Camera", bpy.data.cameras.new("Camera"), (0, -10, 2))
camera.rotation_euler = (math.radians(90), 0, 0)
"""


def run_in_blender(folder, steps, blend=None):
    """Runs `steps` in a headless Blender and returns what each `say()` of them gave."""
    script = folder / "steps.py"
    prelude = PRELUDE.format(
        artgen=str(ARTGEN_DIR), settings=str(comfyui_check.LOCAL_SETTINGS), script=str(MODEL3D / "blender_level.py"), prefix=RESULT_PREFIX
    )
    script.write_text(prelude + steps, encoding="utf-8")
    command = [BLENDER, "--background", "--factory-startup", "--python-exit-code", "1", "--python", str(script)]
    run = subprocess.run(command, capture_output=True, stdin=subprocess.DEVNULL, timeout=RUN_LIMIT_S, check=False)
    output = run.stdout.decode("utf-8", "replace")
    assert run.returncode == 0, output[-1500:] + run.stderr.decode("utf-8", "replace")[-1500:]
    return [json.loads(line[len(RESULT_PREFIX) :]) for line in output.splitlines() if line.startswith(RESULT_PREFIX)]


def make_app(folder):
    root = folder / "app"
    (root / "assets").mkdir(parents=True)
    return root


def use_engine(program):
    Path(comfyui_check.LOCAL_SETTINGS).write_text(json.dumps({"engineProgram": str(program)}), encoding="utf-8")


def export_hall(folder, root, more=""):
    """Saves the hall as `Hall.blend` and exports it from edit mode: (result, what the person had, what they have)."""
    (said,) = run_in_blender(
        folder,
        HALL
        + more
        + f"""
blend = Path({str(folder / "Hall.blend")!r})
bpy.context.view_layer.objects.active = crate
crate.select_set(True)
bpy.ops.wm.save_as_mainfile(filepath=str(blend))
bpy.ops.object.mode_set(mode="EDIT")


def state():
    return [
        sorted((o.name, o.instance_type, o.select_get()) for o in bpy.context.view_layer.objects),
        sorted(o.name for o in bpy.data.objects),
        sorted(m.name for m in bpy.data.meshes),
        [s.name for s in bpy.data.scenes],
        bpy.context.scene.name,
        crate.mode,
        blend.stat().st_mtime_ns,
    ]


before = state()
result = level.export_level({str(root)!r})
say(result=result, before=before, after=state())
""",
    )
    return said["result"], said["before"], said["after"]


def rotate(rotation, vector):
    """`vector` turned by the quaternion (x, y, z, w)."""
    x, y, z, w = rotation
    cross = lambda a, b: (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])
    turn = cross((x, y, z), vector)
    again = cross((x, y, z), turn)
    return tuple(value + 2 * (w * first + second) for value, first, second in zip(vector, turn, again))


def mesh_places(model):
    """Where the meshes of a file without a turned node lie."""
    nodes = model.json["nodes"]
    places = []
    pending = [(index, (0, 0, 0)) for index in model.json["scenes"][0]["nodes"]]
    while pending:
        index, origin = pending.pop()
        node = nodes[index]
        assert "rotation" not in node and "scale" not in node, node
        here = tuple(a + b for a, b in zip(origin, node.get("translation", (0, 0, 0))))
        if "mesh" in node:
            places.append(here)
        pending += [(child, here) for child in node.get("children", ())]
    return places


@needs_blender
def test_a_hall_becomes_a_model_per_piece_and_a_layout_of_their_places(tmp_path):
    root = make_app(tmp_path)
    use_engine(stand_in(tmp_path, READS))
    result, before, after = export_hall(tmp_path, root)
    assert result["ok"] is True and result["problems"] == [], result
    assert sorted(Path(path).name for path in result["written"]) == ["Crate.glb", "Wall.glb"]
    assert result["kept"] == [] and Path(result["layout"]) == (root / "assets/layouts/Hall.glb").resolve()
    assert after == before and before[5] == "EDIT"

    for name, triangles in (("Wall", 12), ("Crate", 24)):  # the crate's modifier is applied
        model = Glb(root / f"assets/models/{name}.glb")
        assert model.triangles() == triangles
        (place,) = mesh_places(model)
        assert place == pytest.approx((0, 0, 0), abs=1e-5), name

    layout = Glb(root / "assets/layouts/Hall.glb")
    assert layout.chunks == 1 and not {"meshes", "materials", "images", "animations"} & layout.json.keys()
    nodes = {node["name"]: node for node in layout.json["nodes"]}
    assert sorted(nodes) == ["Camera", "Crate", "Lamp", "Shelf", "Sign", "Sun", "WallA", "WallB"]
    assert {name: node["extras"]["model"] for name, node in nodes.items() if "extras" in node} == {"WallA": "Wall", "WallB": "Wall", "Crate": "Crate"}
    children = {name: [layout.json["nodes"][child]["name"] for child in node.get("children", ())] for name, node in nodes.items()}
    assert children["WallA"] == ["Sign"] and children["Shelf"] == ["Crate"] and children["WallB"] == []
    # Blender's +Z up is glTF's +Y up, and its +Y is -Z
    assert nodes["WallA"]["translation"] == pytest.approx((5, 0, 0), abs=1e-5)
    assert nodes["WallB"]["translation"] == pytest.approx((0, 0, -5), abs=1e-5)
    assert nodes["WallB"]["rotation"] == pytest.approx((0, HALF_TURN_ROOT, 0, HALF_TURN_ROOT), abs=1e-5)
    assert nodes["WallB"]["scale"] == pytest.approx((2, 2, 2), abs=1e-5)
    assert rotate(nodes["Sun"]["rotation"], (0, 0, -1)) == pytest.approx((0, -(0.75**0.5), -0.5), abs=1e-5)
    assert rotate(nodes["Camera"].get("rotation", (0, 0, 0, 1)), (0, 0, -1)) == pytest.approx((0, 0, -1), abs=1e-5)
    assert "camera" in nodes["Camera"]
    lights = layout.json["extensions"]["KHR_lights_punctual"]["lights"]
    sun = lights[nodes["Sun"]["extensions"]["KHR_lights_punctual"]["light"]]
    assert sun["type"] == "directional" and sun["intensity"] == pytest.approx(1.0)


@needs_blender
def test_a_model_that_is_there_is_left_alone_unless_asked(tmp_path):
    root = make_app(tmp_path)
    use_engine(stand_in(tmp_path, READS))
    export_hall(tmp_path, root)
    wall = root / "assets/models/Wall.glb"
    wall.write_bytes(b"published by hand")
    steps = f"""
result = level.export_level({str(root)!r}, "Hall")
say(result=result)
sys.argv += ["--", "--app", {str(root)!r}, "--name", "Other", "--update-models"]
try:
    runpy.run_path(SCRIPT, run_name="__main__")
except SystemExit as exit:
    say(code=exit.code, wall=Path({str(wall)!r}).read_bytes()[:4].decode("ascii"))
"""
    first, command = run_in_blender(tmp_path, HALL + steps)
    assert first["result"]["written"] == [] and len(first["result"]["kept"]) == 2, first
    assert command == {"code": 0, "wall": "glTF"}
    assert (root / "assets/layouts/Other.glb").is_file()


@needs_blender
def test_what_cannot_be_exported_is_named(tmp_path):
    root = make_app(tmp_path)
    use_engine(stand_in(tmp_path, READS))
    more = """
cube("Twin", location=(8, 0, 0), mesh="wall")
cube("Slashed", location=(12, 0, 0), mesh="a/b")
other = cube("CrateB", location=(16, 0, 0), mesh="Spare")
other.data = crate.data
add("Path", bpy.data.curves.new("Path", "CURVE"))
add("Panel", bpy.data.lights.new("Panel", "AREA"))
cube("Ghost").hide_set(True)
cube("UCX_Loose", location=(20, 0, 0))
wall.objects.link(bpy.data.objects.new("Glow", bpy.data.lights.new("Glow", "POINT")))
wall.objects.link(bpy.data.objects.new("Eye", bpy.data.cameras.new("Eye")))
"""
    result, before, after = export_hall(tmp_path, root, more)
    assert result["ok"] is True and after == before, result
    assert sorted(Path(path).name for path in result["written"]) == ["Crate.glb", "Wall.glb"]
    problems = " / ".join(result["problems"])
    for said in ("'wall' is not exported", "'a/b' is not exported", "'Crate' have different modifiers", "'Path'", "'Panel'", "'UCX_Loose'", "'Glow'", "'Eye'"):
        assert said in problems, problems
    assert len(result["problems"]) == 8, problems
    nodes = {node["name"]: node for node in Glb(root / "assets/layouts/Hall.glb").json["nodes"]}
    assert "Ghost" not in nodes and "UCX_Loose" not in nodes
    # A place of a piece without a model never takes the model of another piece
    assert nodes["Twin"]["extras"]["model"] == "wall (not exported)"


@needs_blender
def test_without_an_engine_nothing_is_written(tmp_path):
    root = make_app(tmp_path)
    Path(comfyui_check.LOCAL_SETTINGS).write_text("{}", encoding="utf-8")
    result, before, after = export_hall(tmp_path, root)
    assert result["ok"] is False and "engineProgram" in result["error"] and after == before, result
    assert not [path for path in root.rglob("*") if path.is_file()]


@needs_blender
def test_the_engine_imports_the_layout_a_hall_exports(tmp_path):
    checker = debug_stress_executable()
    players = (preset_executable(preset, "BagiPlayer") for preset in DEBUG_PRESETS)
    player = next((path for path in players if path.is_file()), None)
    if checker is None or player is None:
        pytest.skip("no Debug BagiStress and BagiPlayer build")
    root = tmp_path / "app"
    create_project(root, "Level")
    (root / "assets").mkdir(exist_ok=True)
    use_engine(checker)
    result, _, _ = export_hall(tmp_path, root)
    assert result["ok"] is True and result["problems"] == [], result

    session = AppSession()
    try:
        session.launch(exe=str(player), editor=True, project=str(root))
        if session.call("status")["runMode"] != "Editor":
            pytest.skip("this build has no editor")
        answer = session.call("scene_import_layout", {"file": "assets/layouts/Hall.glb"})
        assert answer["skipped"] == [] and answer["changed"] is True, answer
        assert {"Hall/WallA", "Hall/WallB", "Hall/Shelf/Crate"} <= set(answer["added"])
        for node, model in (("Hall/WallA", "Wall"), ("Hall/WallB", "Wall"), ("Hall/Shelf/Crate", "Crate")):
            held = session.call("scene_get", {"node": node, "component": "ModelRendererComponent"})["fields"]
            assert f"assets/models/{model}.glb" in held.values(), held
        validation = session.call("content_validate", {})
        assert validation["errors"] == 0, validation
    finally:
        session.close()
