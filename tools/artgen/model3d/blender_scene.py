"""
Builds the scene of model_scene.py in Blender (tools/artgen/model3d/CLAUDE.md, "A scene of a batch") from its job file and saves it:

    blender --background --factory-startup --python blender_scene.py -- --job <file>

The job holds every number of the layout and the view. A line of JSON is printed per model and one at the end. It runs inside
Blender (`bpy`) and never outside it.
"""

import argparse
import json
import math
import sys
from pathlib import Path

import bpy
import numpy
from mathutils import Euler, Vector

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().with_name("collision")))

from blender_gltf import import_gltf  # noqa: E402
from collision_names import is_part  # noqa: E402

MODEL_PREFIX = "ARTGEN_SCENE_MODEL "
REPORT_PREFIX = "ARTGEN_SCENE "
# The collection the glTF importer puts its bone shapes into and hides: no part of a model
HELPERS_COLLECTION = "glTF_not_exported"
# The kinds of data an import adds, removed again when the model fails
DATA_KINDS = ("objects", "meshes", "armatures", "materials", "images", "actions", "node_groups", "textures", "collections",
              "cameras", "lights")
LABEL_COLOUR = (0.8, 0.8, 0.8, 1.0)
FAILED_COLOUR = (1.0, 0.25, 0.02, 1.0)
SUN_ENERGY = 3.0
SUN_ROTATION = (math.radians(45.0), 0.0, math.radians(30.0))
ERROR_LENGTH = 300


def report(prefix, data):
    # The leading newline keeps the line whole after whatever Blender's own buffered output left unfinished
    print("\n" + prefix + json.dumps(data, separators=(",", ":")), flush=True)


def sentence_of(error):
    return " ".join(str(error).split())[:ERROR_LENGTH] or type(error).__name__


def empty_the_factory_scene():
    """Removes the factory file's cube, camera and lamp and keeps its screens, which hold the view the file opens with."""
    for obj in list(bpy.data.objects):
        bpy.data.objects.remove(obj)
    for kind in ("meshes", "cameras", "lights", "materials", "collections"):
        data = getattr(bpy.data, kind)
        for item in list(data):
            if item.users == 0 or kind == "collections":
                data.remove(item)


def snapshot():
    return {kind: set(getattr(bpy.data, kind)) for kind in DATA_KINDS}


def new_since(before, kind):
    return [item for item in getattr(bpy.data, kind) if item not in before[kind]]


def remove_since(before):
    if bpy.context.object and bpy.context.object.mode != "OBJECT":
        bpy.ops.object.mode_set(mode="OBJECT")
    for kind in DATA_KINDS:
        data = getattr(bpy.data, kind)
        for item in new_since(before, kind):
            data.remove(item)


def shrink_and_pack(images, side):
    """Scales an image whose side is over `side`, keeping its aspect, and packs it: scaling alone leaves the packed bytes as they
    were, so the saved file would open with the large ones."""
    for image in images:
        if image.source not in {"FILE", "GENERATED"}:
            continue
        width, height = image.size
        longest = max(width, height)
        if longest > side:
            image.scale(max(1, width * side // longest), max(1, height * side // longest))
            image.pack()
        elif longest and not image.packed_file:
            image.pack()
        image.buffers_free()


def bounds_of(meshes):
    """The (lowest, highest) corner of the evaluated vertices in the world."""
    depsgraph = bpy.context.evaluated_depsgraph_get()
    low = numpy.full(3, numpy.inf)
    high = numpy.full(3, -numpy.inf)
    for obj in meshes:
        evaluated = obj.evaluated_get(depsgraph)
        mesh = evaluated.to_mesh()
        try:
            points = numpy.empty(len(mesh.vertices) * 3, dtype=numpy.float32)
            mesh.vertices.foreach_get("co", points)
            if points.size:
                matrix = numpy.array(evaluated.matrix_world)
                world = points.reshape(-1, 3) @ matrix[:3, :3].T + matrix[:3, 3]
                low = numpy.minimum(low, world.min(axis=0))
                high = numpy.maximum(high, world.max(axis=0))
        finally:
            evaluated.to_mesh_clear()
    return Vector(low.tolist()), Vector(high.tolist())


def import_model(entry, size, texture_size, collection):
    """Imports the model into `collection` under an empty named after its label, which alone is moved and scaled, so that the
    model's own transforms and clips stay. Raises on a file that cannot be imported or placed."""
    before = snapshot()
    if "FINISHED" not in import_gltf(entry["file"]):
        raise ValueError("Blender could not import the file")
    helpers = bpy.data.collections.get(HELPERS_COLLECTION)
    hidden = set(helpers.objects) if helpers else set()
    objects = [obj for obj in new_since(before, "objects") if obj not in hidden]
    meshes = [obj for obj in objects if obj.type == "MESH" and obj.data.vertices and not is_part(obj)]
    if not meshes:
        raise ValueError("the file holds no mesh")

    for obj in objects:
        for other in list(obj.users_collection):
            other.objects.unlink(obj)
        collection.objects.link(obj)
        if obj.type == "ARMATURE":
            obj.show_in_front = False
        if is_part(obj):
            # It moves with its model and is never seen
            obj.hide_viewport = obj.hide_render = True
    holder = bpy.data.objects.new(entry["label"], None)
    collection.objects.link(holder)
    members = set(objects)
    for obj in objects:
        if obj.parent not in members:
            obj.parent = holder

    bpy.context.view_layer.update()
    low, high = bounds_of(meshes)
    longest = max(high - low)
    if not math.isfinite(longest) or longest <= 0.0:
        raise ValueError("the model has no size")
    scale = size / longest
    x, y = entry["position"]
    holder.scale = (scale, scale, scale)
    holder.location = (x - scale * (low.x + high.x) / 2, y - scale * (low.y + high.y) / 2, -scale * low.z)

    shrink_and_pack(new_since(before, "images"), texture_size)


def label_material(name, colour):
    """An emission material: the label reads the same under any light."""
    material = bpy.data.materials.new(name)
    if material.node_tree is None:
        material.use_nodes = True
    nodes = material.node_tree.nodes
    nodes.clear()
    emission = nodes.new("ShaderNodeEmission")
    emission.inputs["Color"].default_value = colour
    output = nodes.new("ShaderNodeOutputMaterial")
    material.node_tree.links.new(emission.outputs["Emission"], output.inputs["Surface"])
    material.diffuse_color = colour
    return material


def add_label(entry, material, collection):
    """The model's name, lying on the floor in front of it."""
    curve = bpy.data.curves.new(entry["label"] + " label", "FONT")
    curve.body = entry["label"]
    curve.size = entry["labelSize"]
    curve.align_x = "CENTER"
    curve.align_y = "CENTER"
    curve.materials.append(material)
    obj = bpy.data.objects.new(curve.name, curve)
    obj.location = (*entry["labelPosition"], 0.0)
    collection.objects.link(obj)


def add_light_and_camera(view):
    scene = bpy.context.scene
    sun_data = bpy.data.lights.new("Sun", "SUN")
    sun_data.energy = SUN_ENERGY
    sun = bpy.data.objects.new("Sun", sun_data)
    sun.rotation_euler = SUN_ROTATION
    scene.collection.objects.link(sun)

    elevation = math.radians(view["elevation"])
    camera_data = bpy.data.cameras.new("Camera")
    camera_data.lens = view["lens"]
    camera_data.sensor_width = view["sensor"]
    camera_data.clip_end = view["clipEnd"]
    camera = bpy.data.objects.new("Camera", camera_data)
    camera.location = Vector(view["center"]) + Vector((0.0, -math.cos(elevation), math.sin(elevation))) * view["distance"]
    camera.rotation_euler = (math.radians(90.0) - elevation, 0.0, 0.0)
    scene.collection.objects.link(camera)
    scene.camera = camera


def set_the_viewports(view):
    """Every 3D view of the file's screens: textures shown, the whole grid seen from the front and above."""
    rotation = Euler((math.radians(90.0 - view["elevation"]), 0.0, 0.0)).to_quaternion()
    areas = (area for screen in bpy.data.screens for area in screen.areas if area.type == "VIEW_3D")
    for space in (space for area in areas for space in area.spaces if space.type == "VIEW_3D"):
        space.shading.type = "MATERIAL"
        space.overlay.show_relationship_lines = False
        space.lens = view["lens"]
        space.clip_end = view["clipEnd"]
        region = space.region_3d
        region.view_perspective = "PERSP"
        region.view_location = view["center"]
        region.view_distance = view["distance"]
        region.view_rotation = rotation


def build(job):
    """Builds and saves the scene of `job`; returns the final report."""
    empty_the_factory_scene()
    collections = {}
    for row in job["rows"]:
        collections[row] = bpy.data.collections.new(row)
        bpy.context.scene.collection.children.link(collections[row])
    usual = label_material("Label", LABEL_COLOUR)
    warning = label_material("Label failed", FAILED_COLOUR)

    placed = 0
    for index, entry in enumerate(job["models"]):
        collection = collections[entry["row"]]
        before = snapshot()
        try:
            import_model(entry, job["modelSize"], job["textureSize"], collection)
        except Exception as error:  # Blender's errors on a file it cannot read are a reason of the report, the others go on
            remove_since(before)
            add_label(entry, warning, collection)
            report(MODEL_PREFIX, {"index": index, "ok": False, "error": sentence_of(error)})
        else:
            add_label(entry, usual, collection)
            placed += 1
            report(MODEL_PREFIX, {"index": index, "ok": True})

    if not placed:
        return {"ok": False, "error": f"none of the {len(job['models'])} models could be imported"}
    add_light_and_camera(job["view"])
    set_the_viewports(job["view"])
    if "FINISHED" not in bpy.ops.wm.save_as_mainfile(filepath=job["out"], compress=True):
        return {"ok": False, "error": "Blender could not save the scene"}
    return {"ok": True, "placed": placed, "failed": len(job["models"]) - placed, "blender": bpy.app.version_string}


def main():
    try:
        parser = argparse.ArgumentParser(prog="blender_scene.py", exit_on_error=False)
        parser.add_argument("--job", required=True)
        arguments = parser.parse_args(sys.argv[sys.argv.index("--") + 1 :])
        result = build(json.loads(Path(arguments.job).read_text(encoding="utf-8")))
    except Exception as error:
        result = {"ok": False, "error": f"{type(error).__name__}: {sentence_of(error)}"}
    report(REPORT_PREFIX, result)
    sys.exit(0 if result["ok"] else 1)


if "--" in sys.argv and "--job" in sys.argv[sys.argv.index("--") :]:
    main()
