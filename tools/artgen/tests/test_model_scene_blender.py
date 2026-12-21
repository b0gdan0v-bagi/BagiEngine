"""The scene of a batch in a real headless Blender (model3d/blender_scene.py): the command builds it from models made by
blender_models.py and a probe script reopens the saved file. Skipped without Blender; rows, layout and the run around Blender are
tested in test_model_scene.py."""

import hashlib
import json
import shutil
import struct
import subprocess
import sys
from pathlib import Path

import pytest

ARTGEN_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ARTGEN_DIR / "model3d"))

import model_scene  # noqa: E402

BLENDER = model_scene.artgen_blender.find_blender()
MODELS_SCRIPT = Path(__file__).with_name("blender_models.py")
RUN_LIMIT_S = 600
IMAGE_SIDE = 64
TEXTURE_SIZE = 32
PROBE_PREFIX = "SCENE_PROBE "
# Where the glTF importer keeps its bone shapes
HELPERS_COLLECTION = "glTF_not_exported"
# What the saved file holds, printed as one line
PROBE = """
import json
import bpy
from mathutils import Vector

def bounds(holder):
    depsgraph = bpy.context.evaluated_depsgraph_get()
    points = []
    for obj in holder.children_recursive:
        if obj.type == "MESH":
            evaluated = obj.evaluated_get(depsgraph)
            points += [evaluated.matrix_world @ vertex.co for vertex in evaluated.to_mesh().vertices]
            evaluated.to_mesh_clear()
    low = [min(point[axis] for point in points) for axis in range(3)]
    high = [max(point[axis] for point in points) for axis in range(3)]
    return {"longest": max(b - a for a, b in zip(low, high)), "low": low, "high": high}

collections = {}
for collection in bpy.context.scene.collection.children:
    holders, labels = {}, {}
    for obj in collection.objects:
        if obj.type == "EMPTY" and obj.parent is None:
            holders[obj.name] = bounds(obj)
        elif obj.type == "FONT":
            labels[obj.data.body] = {"at": list(obj.location), "width": obj.dimensions.x,
                                     "colour": list(obj.data.materials[0].diffuse_color)}
    collections[collection.name] = {"holders": holders, "labels": labels}
helpers = bpy.data.collections.get("glTF_not_exported")
spaces = [space for screen in bpy.data.screens for area in screen.areas if area.type == "VIEW_3D"
          for space in area.spaces if space.type == "VIEW_3D"]
print("SCENE_PROBE " + json.dumps({
    "collections": collections,
    "loose": sorted(obj.name for obj in bpy.context.scene.collection.objects),
    "images": [{"packed": image.packed_file is not None, "size": list(image.size)}
               for image in bpy.data.images if image.source in {"FILE", "GENERATED"}],
    "views": [{"shading": space.shading.type, "perspective": space.region_3d.view_perspective,
               "distance": space.region_3d.view_distance, "lines": space.overlay.show_relationship_lines} for space in spaces],
    "lights": [obj.data.type for obj in bpy.context.scene.objects if obj.type == "LIGHT"],
    "camera": bpy.context.scene.camera is not None,
    "actions": len(bpy.data.actions),
    "helpers": {"objects": len(helpers.objects), "hidden": helpers.hide_viewport} if helpers else None,
}))
"""

pytestmark = pytest.mark.skipif(BLENDER is None, reason="no Blender found")


def blender(*arguments):
    command = [BLENDER, "--background", "--factory-startup", "--python-exit-code", "1", *arguments]
    return subprocess.run(command, capture_output=True, stdin=subprocess.DEVNULL, timeout=RUN_LIMIT_S, check=False)


def glb_without_a_mesh():
    """A file Blender imports, which brings one empty node."""
    gltf = {"asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"name": "nothing"}]}
    chunk = json.dumps(gltf).encode()
    chunk += b" " * (-len(chunk) % 4)
    return struct.pack("<4sII", b"glTF", 2, 20 + len(chunk)) + struct.pack("<I4s", len(chunk), b"JSON") + chunk


def hashes(folder):
    return {path.name: hashlib.sha256(path.read_bytes()).hexdigest() for path in folder.iterdir()}


@pytest.fixture(scope="module")
def built(tmp_path_factory):
    """The command run once over a small batch: (its process, the source hashes before and after, what the probe read)."""
    made = tmp_path_factory.mktemp("made")
    run = blender("--python", str(MODELS_SCRIPT), "--", "--out", str(made), "--image-side", str(IMAGE_SIDE), "small", "skinned")
    assert run.returncode == 0, run.stderr.decode("utf-8", "replace")[-600:]
    batch = tmp_path_factory.mktemp("batch")
    for name, source in (("cup_1", "small"), ("cup_2", "small"), ("rig_7", "skinned")):
        shutil.copy(made / f"{source}.glb", batch / f"{name}.glb")
    shutil.copy(made / "small.glb", batch / "cup_3.raw.glb")
    (batch / "rig_7.artgen.json").write_text(json.dumps({"name": "chain"}), encoding="utf-8")
    (batch / "broken_1.glb").write_bytes(b"not a model")
    (batch / "hollow_1.glb").write_bytes(glb_without_a_mesh())
    before = hashes(batch)

    folder = tmp_path_factory.mktemp("scene")
    scene = folder / "scene.blend"
    command = [sys.executable, str(model_scene.__file__), str(batch), "--out", str(scene),
               "--texture-size", str(TEXTURE_SIZE), "--blender", BLENDER]
    process = subprocess.run(command, capture_output=True, stdin=subprocess.DEVNULL, timeout=RUN_LIMIT_S, check=False,
                             encoding="utf-8", errors="replace")
    assert process.returncode == 0, process.stdout[-600:] + process.stderr[-600:]
    assert [path.name for path in folder.iterdir()] == ["scene.blend"]

    probe = folder / "probe.py"
    probe.write_text(PROBE, encoding="utf-8")
    run = blender(str(scene), "--python", str(probe))
    lines = [line for line in run.stdout.decode("utf-8", "replace").splitlines() if line.startswith(PROBE_PREFIX)]
    assert lines, run.stderr.decode("utf-8", "replace")[-600:]
    return process, (before, hashes(batch)), json.loads(lines[-1][len(PROBE_PREFIX):])


def test_a_collection_per_object_holds_its_models_and_labels(built):
    _, _, scene = built
    held = {name: (sorted(content["holders"]), sorted(content["labels"])) for name, content in scene["collections"].items()
            if name != HELPERS_COLLECTION}
    assert held == {"broken": ([], ["broken_1"]), "chain": (["rig_7"], ["rig_7"]), "cup": (["cup_1", "cup_2"], ["cup_1", "cup_2"]),
                    "hollow": ([], ["hollow_1"])}
    # A failed import leaves nothing behind
    assert scene["loose"] == ["Camera", "Sun"]


def test_each_model_has_one_size_and_stands_on_the_floor_before_its_label(built):
    _, _, scene = built
    for content in scene["collections"].values():
        for name, bounds in content["holders"].items():
            assert bounds["longest"] == pytest.approx(model_scene.MODEL_SIZE, rel=1e-3), name
            assert bounds["low"][2] == pytest.approx(0.0, abs=1e-3), name
            label = content["labels"][name]
            assert (bounds["low"][0] + bounds["high"][0]) / 2 == pytest.approx(label["at"][0], abs=1e-3), name
            assert label["at"][1] < bounds["low"][1] and label["at"][2] == 0.0, name
            assert 0 < label["width"] < model_scene.COLUMN_STEP, name


def test_a_model_that_fails_is_named_and_keeps_its_label(built):
    process, _, scene = built
    assert "broken_1.glb failed: " in process.stderr and "[1/5] broken_1: failed: " in process.stdout
    assert "hollow_1.glb failed: the file holds no mesh" in process.stderr
    collections = scene["collections"]
    assert collections["broken"]["labels"]["broken_1"]["colour"] != collections["cup"]["labels"]["cup_1"]["colour"]


def test_every_texture_is_packed_within_the_texture_size(built):
    _, _, scene = built
    assert scene["images"]
    for image in scene["images"]:
        assert image["packed"] and max(image["size"]) == TEXTURE_SIZE, image


def test_the_file_opens_ready_to_look(built):
    _, _, scene = built
    distance = model_scene.view_of(2 * model_scene.COLUMN_STEP, 4 * model_scene.ROW_STEP)["distance"]
    assert scene["views"]
    for view in scene["views"]:
        assert (view["shading"], view["perspective"], view["lines"]) == ("MATERIAL", "PERSP", False)
        assert view["distance"] == pytest.approx(distance)
    assert scene["lights"] == ["SUN"] and scene["camera"]
    # The skinned model keeps its clip, and the importer's bone shapes stay out of sight
    assert scene["actions"] >= 1
    assert scene["helpers"]["objects"] >= 1 and scene["helpers"]["hidden"]


def test_the_sources_are_only_read(built):
    _, (before, after), _ = built
    assert after == before
