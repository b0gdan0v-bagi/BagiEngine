"""
The pictures of model_views.py (tools/artgen/model3d/CLAUDE.md, "Pictures of a model"), rendered in Blender: run by it as

    blender --background --factory-startup --python blender_views.py -- --job FILE

where FILE is {"models": [{"source": a .glb, "picture": the PNG to write}]}. Each model is reported on lines of EVENT_PREFIX by its
place in that list. It runs inside Blender (`bpy`) and never outside it.
"""

import itertools
import json
import math
import sys
import tempfile
from pathlib import Path

import bpy
import numpy
from mathutils import Matrix, Vector

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().with_name("collision")))

import artgen_cutout  # noqa: E402
from blender_gltf import import_gltf  # noqa: E402
from collision_names import is_part  # noqa: E402

EVENT_PREFIX = "ARTGEN_VIEW "

# The picture: the three-quarter view in a band across the top, the other views in square cells in a row below it
BAND_SIZE = (768, 512)
CELL_SIDE = 256
PICTURE_SIZE = (BAND_SIZE[0], BAND_SIZE[1] + CELL_SIDE)
# (azimuth, elevation) of the camera in degrees. Azimuth 0 looks at the glTF's +Z side, which the importer turns to Blender's -Y;
# 90 looks at its +X side.
BAND_VIEW = (35.0, 25.0)
CELL_VIEWS = ((90.0, 0.0), (180.0, 0.0), (0.0, 90.0))  # side, back, top with the front at the bottom
# The frame over the projected box of the model
MARGIN = 1.12
# Of the model's radius: the least a frame spans, for a shape that has no width in a view
MIN_FRAME = 0.02
CAMERA_DISTANCE = 3.0  # radiuses from the centre, the clip planes a radius beyond the model on each side

# The grey behind every picture, as written into the file
BACKGROUND = 200
FILL_COLOUR = (1.0, 1.0, 1.0)
FILL_STRENGTH = 0.35
# Sun lights as (right, up, towards the camera) of the view, so that every view is lit alike, and their strength
LIGHTS = (((-0.5, 0.6, 0.65), 2.0), ((0.75, 0.1, 0.65), 0.8), ((0.2, 0.7, -0.7), 1.0))
SAMPLES = 16
# Blender's id of EEVEE differs between versions
ENGINES = ("BLENDER_EEVEE_NEXT", "BLENDER_EEVEE")
# The collection the importer puts its own helpers into (the shape of a bone)
HELPER_COLLECTION = "glTF_not_exported"


class ViewError(Exception):
    """A model that cannot be shown; the sentence is its `error`."""


def _drawn_meshes():
    """The meshes the file draws: neither the importer's bone shapes nor collision parts, which would widen the frame, add triangles
    and cover the model."""
    helpers = set()
    collection = bpy.data.collections.get(HELPER_COLLECTION)
    if collection:
        helpers.update(collection.all_objects)
    for obj in bpy.context.scene.objects:
        if obj.type == "ARMATURE":
            helpers.update(bone.custom_shape for bone in obj.pose.bones if bone.custom_shape)
    helpers.update(obj for obj in bpy.context.scene.objects if is_part(obj))
    for obj in helpers:
        obj.hide_render = True
    return [obj for obj in bpy.context.scene.objects if obj.type == "MESH" and obj not in helpers and not obj.hide_render]


def _measure(meshes):
    """(triangles, lowest corner, highest corner) of the meshes as they are shown, skins posed, in Blender's axes."""
    depsgraph = bpy.context.evaluated_depsgraph_get()
    triangles = 0
    lows, highs = [], []
    for obj in meshes:
        evaluated = obj.evaluated_get(depsgraph)
        mesh = evaluated.to_mesh()
        try:
            mesh.calc_loop_triangles()
            triangles += len(mesh.loop_triangles)
            if not mesh.vertices:
                continue
            points = numpy.empty(len(mesh.vertices) * 3, dtype=numpy.float32)
            mesh.vertices.foreach_get("co", points)
            matrix = numpy.array(evaluated.matrix_world, dtype=numpy.float64)
            world = points.reshape(-1, 3) @ matrix[:3, :3].T + matrix[:3, 3]
            lows.append(world.min(axis=0))
            highs.append(world.max(axis=0))
        finally:
            evaluated.to_mesh_clear()
    if not triangles:
        raise ViewError("the model holds no mesh to show")
    return triangles, numpy.min(lows, axis=0), numpy.max(highs, axis=0)


def _gltf_bounds(low, high):
    """The box in the glTF's axes (Y up), as the engine sees the file."""
    low, high = (low[0], low[2], -high[1]), (high[0], high[2], -low[1])
    return {
        "min": [round(float(v), 4) for v in low],
        "max": [round(float(v), 4) for v in high],
        "size": [round(float(b - a), 4) for a, b in zip(low, high)],
    }


def _set_up_scene():
    """The camera, the lights and the look; returns (camera, lights)."""
    scene = bpy.context.scene
    for obj in scene.objects:
        if obj.type in {"CAMERA", "LIGHT"}:
            obj.hide_render = True  # hidden rather than removed: its children keep their places

    for engine in ENGINES:
        try:
            scene.render.engine = engine
            break
        except TypeError:
            continue
    else:
        raise ViewError("this Blender has no EEVEE")
    scene.eevee.taa_render_samples = SAMPLES
    scene.view_settings.view_transform = "Standard"
    scene.render.film_transparent = True
    scene.render.resolution_percentage = 100
    scene.render.dither_intensity = 0.0
    scene.render.image_settings.file_format = "PNG"
    scene.render.image_settings.color_mode = "RGBA"
    scene.render.image_settings.color_depth = "8"

    world = bpy.data.worlds.new("Fill")
    if world.node_tree is None:
        world.use_nodes = True
    nodes = world.node_tree.nodes
    nodes.clear()
    background = nodes.new("ShaderNodeBackground")
    background.inputs["Color"].default_value = (*FILL_COLOUR, 1.0)
    background.inputs["Strength"].default_value = FILL_STRENGTH
    output = nodes.new("ShaderNodeOutputWorld")
    world.node_tree.links.new(background.outputs["Background"], output.inputs["Surface"])
    scene.world = world

    camera = bpy.data.objects.new("View", bpy.data.cameras.new("View"))
    camera.data.type = "ORTHO"
    camera.data.sensor_fit = "HORIZONTAL"
    scene.collection.objects.link(camera)
    scene.camera = camera
    lights = []
    for _direction, strength in LIGHTS:
        sun = bpy.data.lights.new("Sun", "SUN")
        sun.energy = strength
        sun.use_shadow = False  # the resolution of a shadow is in world units: a small model would show artefacts
        light = bpy.data.objects.new("Sun", sun)
        scene.collection.objects.link(light)
        lights.append(light)
    return camera, lights


def _axes(azimuth, elevation):
    """(right, up, towards the camera) of a view in Blender's axes."""
    azimuth, elevation = math.radians(azimuth), math.radians(elevation)
    towards = Vector((math.sin(azimuth) * math.cos(elevation), -math.cos(azimuth) * math.cos(elevation), math.sin(elevation)))
    # Looking straight down, the image's top is the model's back
    reference = Vector((0.0, 1.0, 0.0)) if abs(towards.z) > 0.99 else Vector((0.0, 0.0, 1.0))
    right = reference.cross(towards).normalized()
    return right, towards.cross(right), towards


def _render(camera, lights, view, size, low, high, target):
    """One view of the box from `low` to `high`, over the background, as rows of RGB from the top."""
    right, up, towards = _axes(*view)
    centre = Vector((low + high) / 2.0)
    radius = float(numpy.linalg.norm(high - low)) / 2.0
    corners = [Vector(corner) - centre for corner in itertools.product(*zip(low, high))]
    across = max(abs(corner.dot(right)) for corner in corners)
    upward = max(abs(corner.dot(up)) for corner in corners)
    width, height = size

    camera.data.ortho_scale = max(2.0 * MARGIN * max(across, upward * width / height), radius * MIN_FRAME)
    camera.data.clip_start = radius * (CAMERA_DISTANCE - 2.0)
    camera.data.clip_end = radius * (CAMERA_DISTANCE + 2.0)
    rotation = Matrix((right, up, towards)).transposed()
    camera.matrix_world = Matrix.Translation(centre + towards * (radius * CAMERA_DISTANCE)) @ rotation.to_4x4()
    for light, (direction, _strength) in zip(lights, LIGHTS):
        light.rotation_euler = (rotation @ Vector(direction)).normalized().to_track_quat("Z", "Y").to_euler()

    scene = bpy.context.scene
    scene.render.resolution_x, scene.render.resolution_y = width, height
    scene.render.filepath = str(target)
    bpy.ops.render.render(write_still=True)

    image = bpy.data.images.load(str(target))
    try:
        pixels = numpy.empty(width * height * 4, dtype=numpy.float32)
        image.pixels.foreach_get(pixels)
    finally:
        bpy.data.images.remove(image)
    pixels = pixels.reshape(height, width, 4)[::-1]  # Blender keeps the bottom row first
    alpha = pixels[:, :, 3:]
    return numpy.rint(pixels[:, :, :3] * 255.0 * alpha + BACKGROUND * (1.0 - alpha)).astype(numpy.uint8)


def _picture(source, target, folder):
    """Writes the picture of the `.glb` at `source` to `target`; returns its `triangles` and `bounds`."""
    bpy.ops.wm.read_factory_settings(use_empty=True)  # which frees the model before
    if "FINISHED" not in import_gltf(source):
        raise ViewError("Blender could not import the file")
    meshes = _drawn_meshes()
    triangles, low, high = _measure(meshes)
    if not (numpy.isfinite(low).all() and numpy.isfinite(high).all() and (high > low).any()):
        raise ViewError("the model has no size")
    camera, lights = _set_up_scene()

    width, height = PICTURE_SIZE
    canvas = numpy.full((height, width, 3), BACKGROUND, dtype=numpy.uint8)
    band_width, band_height = BAND_SIZE
    canvas[:band_height, :band_width] = _render(camera, lights, BAND_VIEW, BAND_SIZE, low, high, folder / "view.png")
    for column, view in enumerate(CELL_VIEWS):
        cell = _render(camera, lights, view, (CELL_SIDE, CELL_SIDE), low, high, folder / "view.png")
        canvas[band_height:, column * CELL_SIDE:(column + 1) * CELL_SIDE] = cell
    target.write_bytes(artgen_cutout.encode_png(width, height, canvas.tobytes()))
    return {"triangles": triangles, "bounds": _gltf_bounds(low, high)}


def _say(**event):
    print(EVENT_PREFIX + json.dumps(event, separators=(",", ":")), flush=True)


def main():
    arguments = sys.argv[sys.argv.index("--") + 1 :]
    job = json.loads(Path(arguments[arguments.index("--job") + 1]).read_text(encoding="utf-8"))
    with tempfile.TemporaryDirectory() as folder:
        for index, model in enumerate(job["models"]):
            _say(event="start", index=index)
            try:
                facts = _picture(Path(model["source"]), Path(model["picture"]), Path(folder))
            except ViewError as error:
                _say(event="done", index=index, ok=False, error=str(error))
            except Exception as error:  # Blender's own errors (a file it cannot read) fail this model alone
                _say(event="done", index=index, ok=False, error=f"{type(error).__name__}: {error}")
            else:
                _say(event="done", index=index, ok=True, **facts)


main()
