"""
Gives a static humanoid `.glb` a skeleton in Blender: Rigify's basic human metarig fitted to the joints rig_fit.py finds, turned
into an app skeleton, the mesh weighted to it, the clips of rig_clips.py added, one `.glb` exported. Run headless,

    blender --background --factory-startup --python-exit-code 1 --python blender_rig.py -- \
        --input A.glb --output B.glb [--settings F]

or from a Blender MCP session with `rig(input, output, settings=None)` of this file. The export settings are the cleanup's
(../export_settings.json). It runs inside Blender (`bpy`) and never outside it.
"""

import argparse
import json
import sys
import tempfile
from pathlib import Path

import addon_utils
import bpy
from mathutils import Matrix, Vector
from mathutils.bvhtree import BVHTree
from mathutils.geometry import intersect_point_line
from mathutils.interpolate import poly_3d_calc

FOLDER = Path(__file__).resolve().parent
# Blender does not put a script's folder on the path
for folder in (str(FOLDER), str(FOLDER.parent)):
    if folder not in sys.path:
        sys.path.append(folder)

import rig_clips  # noqa: E402
import rig_fit  # noqa: E402
from blender_clean import (  # noqa: E402
    CleanError,
    _bounds_of,
    _keeping_the_session,
    _limit_images,
    _limit_influences,
    _selected,
    _triangles_of,
    images_of,
    load_settings,
)
from blender_gltf import import_gltf  # noqa: E402
from collision_names import is_part  # noqa: E402

REPORT_PREFIX = "ARTGEN_RIG "
# Heat weighting fails on a mesh that is tiny or huge: it is solved on a copy this many units high.
WEIGH_HEIGHT = 2.0
# The voxel of the proxy, a share of the height: small enough that the thighs stay apart.
PROXY_VOXEL_SHARE = 0.008
# A proxy with more of its vertices than this left without weight means that the solve failed.
MAX_UNWEIGHTED_SHARE = 0.5
MIN_WEIGHT = 1e-6
ROOT_BONE_SHARE = 0.05

SIDES = ("L", "R")
ROOT = "root"
# The metarig's bones that have no part in the game skeleton, and those merged into the bone below them.
DROPPED = ("breast", "pelvis", "heel.02")
MERGED = (("spine.003", "spine.002"), ("spine.005", "spine.004"))
# The metarig's names to the skeleton's, in an order that frees each name before it is taken.
MIDDLE_NAMES = (("spine", "hips"), ("spine.001", "spine"), ("spine.002", "chest"), ("spine.004", "neck"), ("spine.006", "head"))
SIDE_NAMES = (("upper_arm", "upperarm"),)
# Where a bone starts and ends, as landmarks of rig_fit; a side's bone takes its side's.
MIDDLE_BONES = {
    "hips": ("hips", "spine"),
    "spine": ("spine", "chest"),
    "chest": ("chest", "neck"),
    "neck": ("neck", "head"),
    "head": ("head", "head_top"),
}
SIDE_BONES = {
    "shoulder": ("clavicle", "shoulder"),
    "upperarm": ("shoulder", "elbow"),
    "forearm": ("elbow", "wrist"),
    "hand": ("wrist", "hand_tip"),
    "thigh": ("hip", "knee"),
    "shin": ("knee", "ankle"),
    "foot": ("ankle", "ball"),
    "toe": ("ball", "toe_tip"),
}
JOINT_COUNT = 1 + len(MIDDLE_BONES) + len(SIDES) * len(SIDE_BONES)


class RigError(CleanError):
    """A rig that cannot go on; the sentence is the report's `error`."""


def _import(input):
    """The mesh objects of the file, its collision parts, and the other objects and actions it brought."""
    objects = set(bpy.data.objects)
    actions = set(bpy.data.actions)
    if "FINISHED" not in import_gltf(input):
        raise RigError(f"Blender could not import {input.name}")
    imported = [obj for obj in bpy.data.objects if obj not in objects]
    meshes = [obj for obj in imported if obj.type == "MESH" and not is_part(obj)]
    parts = [obj for obj in imported if is_part(obj)]
    if any(obj.type == "ARMATURE" for obj in imported):
        raise RigError(f"{input.name} already has a skeleton: only a static model is rigged")
    if not meshes:
        raise RigError(f"{input.name} holds no mesh")
    others = [obj for obj in imported if obj.type != "MESH"]
    return meshes, parts, others, [action for action in bpy.data.actions if action not in actions]


def _flatten(meshes, others, actions):
    """Puts every mesh into world space with no parent, and drops the nodes and the node animations."""
    bpy.context.view_layer.update()
    worlds = {obj: obj.matrix_world.copy() for obj in meshes}
    for obj in meshes:
        if obj.data.users > 1:
            obj.data = obj.data.copy()
        obj.animation_data_clear()
        if obj.data.shape_keys:
            obj.data.shape_keys.animation_data_clear()
        obj.parent = None
        obj.data.transform(worlds[obj], shape_keys=True)
        if worlds[obj].determinant() < 0.0:
            obj.data.flip_normals()
        obj.matrix_world = Matrix.Identity(4)
    dropped = {"nodes": len(others), "animations": len(actions)}
    for obj in others:
        bpy.data.objects.remove(obj)
    for action in actions:
        bpy.data.actions.remove(action)
    return dropped


def _weighing_transform(meshes):
    """From the model's space to the one the weights are solved in: WEIGH_HEIGHT high, on the floor, around the origin."""
    points = [vertex.co for obj in meshes for vertex in obj.data.vertices]
    if not points:
        raise RigError("the model has no vertices")
    low = [min(point[i] for point in points) for i in range(3)]
    high = [max(point[i] for point in points) for i in range(3)]
    # Before the proxy is made: the voxels of a flat model would be without number.
    rig_fit.require_standing(low, high)
    middle = Vector(((low[0] + high[0]) * 0.5, (low[1] + high[1]) * 0.5, low[2]))
    return Matrix.Scale(WEIGH_HEIGHT / (high[2] - low[2]), 4) @ Matrix.Translation(-middle)


def _link(name, data):
    obj = bpy.data.objects.new(name, data)
    bpy.context.scene.collection.objects.link(obj)
    return obj


def _proxy(meshes, to_weigh):
    """A watertight union of all meshes in the weighing space: the object, its vertices and its triangles."""
    vertices = []
    faces = []
    for obj in meshes:
        base = len(vertices)
        vertices += [to_weigh @ vertex.co for vertex in obj.data.vertices]
        faces += [[base + index for index in polygon.vertices] for polygon in obj.data.polygons]
    mesh = bpy.data.meshes.new("ArtgenProxy")
    mesh.from_pydata(vertices, [], faces)
    proxy = _link("ArtgenProxy", mesh)
    remesh = proxy.modifiers.new("ArtgenRemesh", "REMESH")
    remesh.mode = "VOXEL"
    remesh.voxel_size = PROXY_VOXEL_SHARE * WEIGH_HEIGHT
    bpy.context.view_layer.update()
    remeshed = bpy.data.meshes.new_from_object(proxy.evaluated_get(bpy.context.evaluated_depsgraph_get()))
    proxy.modifiers.remove(remesh)
    proxy.data = remeshed
    remeshed.calc_loop_triangles()
    return (
        proxy,
        [vertex.co.copy() for vertex in remeshed.vertices],
        [tuple(triangle.vertices) for triangle in remeshed.loop_triangles],
    )


def _skeleton(landmarks):
    """The app skeleton made of the metarig, its joints on the landmarks, as one armature object."""
    before = set(bpy.data.objects)
    bpy.ops.object.armature_basic_human_metarig_add()
    (armature,) = [obj for obj in bpy.data.objects if obj not in before]
    armature.name = "Rig"
    armature.data.name = "Rig"
    # The operator adds at the scene's cursor, which a live session may have moved.
    armature.matrix_world = Matrix.Identity(4)
    bpy.context.view_layer.objects.active = armature
    bpy.ops.object.mode_set(mode="EDIT")
    try:
        _reshape(armature.data.edit_bones, landmarks)
    finally:
        bpy.ops.object.mode_set(mode="OBJECT")
    # Blender removes a bone of no length on leaving the edit mode.
    if len(armature.data.bones) != JOINT_COUNT:
        raise RigError(f"the skeleton came out with {len(armature.data.bones)} joints instead of {JOINT_COUNT}")
    armature.data.bones[ROOT].use_deform = False
    return armature


def _reshape(bones, landmarks):
    for bone in bones:
        bone.use_connect = False
    for name in DROPPED:
        for side in SIDES:
            bones.remove(bones[f"{name}.{side}"])
    for name, kept in MERGED:
        for child in list(bones[name].children):
            child.parent = bones[kept]
        bones.remove(bones[name])
    for old, new in MIDDLE_NAMES:
        bones[old].name = new
    for old, new in SIDE_NAMES:
        for side in SIDES:
            bones[f"{old}.{side}"].name = f"{new}.{side}"
    placed = dict(MIDDLE_BONES)
    for name, (start, end) in SIDE_BONES.items():
        for side in SIDES:
            placed[f"{name}.{side}"] = (f"{start}.{side}", f"{end}.{side}")
    for name, (start, end) in placed.items():
        bones[name].head = landmarks[start]
        bones[name].tail = landmarks[end]
    root = bones.new(ROOT)
    root.head = (landmarks["hips"][0], landmarks["hips"][1], 0.0)
    root.tail = (landmarks["hips"][0], landmarks["hips"][1], WEIGH_HEIGHT * ROOT_BONE_SHARE)
    bones["hips"].parent = root


def _solve(proxy, armature):
    """The weights Blender's bone heat gives the proxy: for each of its vertices, {bone: weight}."""
    _selected({proxy, armature})
    bpy.context.view_layer.objects.active = armature
    bpy.ops.object.parent_set(type="ARMATURE_AUTO")
    names = [group.name for group in proxy.vertex_groups]
    weights = [
        {names[entry.group]: entry.weight for entry in vertex.groups if entry.weight > 0.0} for vertex in proxy.data.vertices
    ]
    if sum(1 for entry in weights if not entry) > MAX_UNWEIGHTED_SHARE * len(weights):
        raise RigError("Blender's automatic weights could not be solved for this model (its surface may be broken)")
    return weights


def _nearest_bone(point, segments):
    def distance(name):
        head, tail = segments[name]
        _closest, along = intersect_point_line(point, head, tail)
        return (point - head.lerp(tail, min(1.0, max(0.0, along)))).length

    return min(segments, key=distance)


def _bind(meshes, armature, to_weigh, vertices, triangles, weights, influences):
    """Gives every vertex of the meshes the weights of the nearest point of the proxy, or of the nearest bone where that point has
    none, `influences` of them at most. Returns how many vertices took a bone."""
    tree = BVHTree.FromPolygons(vertices, triangles, all_triangles=True)
    segments = {bone.name: (bone.head_local.copy(), bone.tail_local.copy()) for bone in armature.data.bones if bone.use_deform}
    fallback = 0
    for obj in meshes:
        groups = {name: obj.vertex_groups.get(name) or obj.vertex_groups.new(name=name) for name in segments}
        for vertex in obj.data.vertices:
            point = to_weigh @ vertex.co
            location, _normal, index, _distance = tree.find_nearest(point)
            corners = triangles[index]
            total = {}
            for corner, share in zip(corners, poly_3d_calc([vertices[i] for i in corners], location)):
                for name, weight in weights[corner].items():
                    total[name] = total.get(name, 0.0) + weight * share
            if sum(total.values()) <= MIN_WEIGHT:
                total = {_nearest_bone(point, segments): 1.0}
                fallback += 1
            for name, weight in rig_fit.cut_weights(total, influences).items():
                if weight > 0.0:
                    groups[name].add([vertex.index], weight, "REPLACE")
        obj.modifiers.new("Armature", "ARMATURE").object = armature
        obj.parent = armature
        obj.matrix_parent_inverse = Matrix.Identity(4)
    return fallback


def _export(objects, output, settings):
    _selected(set(objects))
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as folder:
        exported = Path(folder) / "rig.glb"
        arguments = dict(
            settings["gltf"],
            export_influence_nb=settings["influencesPerVertex"],
            export_all_influences=False,
            # With it the exporter takes every action of a live session that names these bones.
            export_anim_single_armature=False,
            # Only what is keyed is written: a sampled clip gets a translation channel wherever rounding moved a bone.
            export_force_sampling=False,
        )
        if "FINISHED" not in bpy.ops.export_scene.gltf(filepath=str(exported), use_selection=True, **arguments):
            raise RigError("Blender could not export the model")
        output.write_bytes(exported.read_bytes())


def _rig_imported(input, output, settings):
    # The parts are flattened with the meshes, so they stay where they were, and are neither weighed nor bound
    meshes, parts, others, actions = _import(input)
    dropped = _flatten(meshes + parts, others, actions)
    to_weigh = _weighing_transform(meshes)
    proxy, vertices, triangles = _proxy(meshes, to_weigh)
    landmarks = rig_fit.fit(vertices, triangles)
    armature = _skeleton(landmarks)
    weights = _solve(proxy, armature)
    bpy.data.objects.remove(proxy)
    fallback = _bind(meshes, armature, to_weigh, vertices, triangles, weights, settings["influencesPerVertex"])
    back = to_weigh.inverted()
    armature.data.transform(back)
    _limit_influences(meshes, settings["influencesPerVertex"])
    # Weightless, but the exporter leaves out a bone that does not deform, and the engine takes the shallowest joint as the root.
    armature.data.bones[ROOT].use_deform = True
    _limit_images(images_of(meshes), settings["maxTextureSide"])
    for obj in meshes:
        obj.data.update()
    bpy.context.view_layer.update()
    with rig_clips.clips(armature, meshes) as clips:
        _export([armature, *meshes, *parts], output, settings)

    def as_gltf(point):
        x, y, z = back @ Vector(point)
        return [round(value, 4) for value in (x, z, -y)]

    return {
        "ok": True,
        "blender": bpy.app.version_string,
        "joints": len(armature.data.bones),
        "clips": clips,
        "landmarks": {name: as_gltf(point) for name, point in landmarks.items()},
        "fallbackVertices": fallback,
        "triangles": sum(_triangles_of(obj) for obj in meshes),
        "bounds": _bounds_of(meshes),
        "dropped": dropped,
    }


def rig(input, output, settings=None):
    """Rigs the static `.glb` at `input` into `output` and returns the report (the object of the ARTGEN_RIG line). Only what this
    call makes is removed again, so a live scene of a Blender session is left as it was. Raises CleanError."""
    settings = load_settings(settings)
    input = Path(input)
    output = Path(output)
    if not input.is_file():
        raise RigError(f"{input} is not a file")
    if bpy.context.mode != "OBJECT":
        bpy.ops.object.mode_set(mode="OBJECT")
    had_rigify = addon_utils.check("rigify")[1]
    # Without default_set Rigify's own registration raises.
    if not had_rigify and addon_utils.enable("rigify", default_set=True) is None:
        raise RigError("Blender has no Rigify add-on to enable")
    try:
        with _keeping_the_session():
            return _rig_imported(input, output, settings)
    except rig_fit.FitError as error:
        raise RigError(str(error)) from error
    finally:
        if not had_rigify:
            addon_utils.disable("rigify", default_set=True)


class _Parser(argparse.ArgumentParser):
    def error(self, message):
        raise RigError(message)


def main(argv=None):
    """The headless entry: arguments after `--`, one report line, exit code 0, or the `ok: false` line and 1."""
    argv = list(sys.argv[sys.argv.index("--") + 1 :]) if argv is None else argv
    try:
        parser = _Parser(prog="blender_rig.py", exit_on_error=False)
        parser.add_argument("--input", required=True)
        parser.add_argument("--output", required=True)
        parser.add_argument("--settings")
        arguments = parser.parse_args(argv)
        report = rig(arguments.input, arguments.output, arguments.settings)
        code = 0
    except CleanError as error:
        report, code = {"ok": False, "error": str(error)}, 1
    except Exception as error:  # Blender's own errors (a file it cannot read) are a sentence of the report too
        report, code = {"ok": False, "error": f"{type(error).__name__}: {error}"}, 1
    print(REPORT_PREFIX + json.dumps(report, separators=(",", ":")), flush=True)
    sys.exit(code)


if __name__ == "__main__" and "--" in sys.argv and "--input" in sys.argv[sys.argv.index("--") :]:
    main()
