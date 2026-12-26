"""
Cleans a `.glb` for the engine in Blender (tools/artgen/model3d/CLAUDE.md, "Cleanup in Blender"): decimates it to a triangle budget,
keeps the joints and the influences within what the engine reads, caps the size of the images, makes its collision parts
(collision/CLAUDE.md) and exports one `.glb` again. Run headless by artgen_blender.py,

    blender --background --factory-startup --python blender_clean.py -- --input A.glb --output B.glb [--triangles N] \
        [--collision-parts N] [--settings F]

or from a Blender MCP session with `clean(input, output, triangles=None, settings=None, collision_parts=None)` of this file.
Every number is in export_settings.json. It runs inside Blender (`bpy`) and never outside it.
"""

import argparse
import contextlib
import json
import re
import sys
import tempfile
from pathlib import Path

import bpy
from mathutils import Vector

# Blender does not put a script's folder on the path
for folder in (str(Path(__file__).resolve().parent), str(Path(__file__).resolve().with_name("collision"))):
    if folder not in sys.path:
        sys.path.append(folder)

import blender_collision  # noqa: E402
from blender_gltf import import_gltf  # noqa: E402
from collision_names import is_part  # noqa: E402

REPORT_PREFIX = "ARTGEN_CLEAN "
SETTINGS_FILE = Path(__file__).resolve().with_name("export_settings.json")
SETTINGS_FORMAT = 1

# A mesh with fewer triangles than this is left alone: a collapse takes a few of them to a shape that is no longer the part.
MIN_MESH_TRIANGLES = 64
# The collapse ratio is measured on the evaluated meshes and corrected until the total is inside the band, at most this many times.
RATIO_ROUNDS = 3
# The corrected ratio aims at this share of the budget, and a total from BAND_LOW of the budget up to the budget is accepted.
RATIO_AIM = 0.97
BAND_LOW = 0.9
MIN_RATIO = 0.001
# The names a group of vertices selects by in the operators of the weights (the deform bones only: the exporter writes no other).
DEFORM_GROUPS = "BONE_DEFORM"

# The kinds of data a clean makes, removed when it is done so that a session of Blender MCP keeps its own scene.
DATA_KINDS = ("objects", "meshes", "armatures", "materials", "images", "actions", "node_groups", "textures")


class CleanError(Exception):
    """A cleanup that cannot go on; the sentence is the report's `error`."""


def load_settings(path=None, triangles=None, collision_parts=None):
    """The effective settings: the file (default beside this script), the triangle budget overridden by `triangles` and the most
    collision parts by `collision_parts`."""
    path = Path(path) if path else SETTINGS_FILE
    try:
        settings = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError) as error:
        raise CleanError(f"settings {path} cannot be read: {error}") from error
    if not isinstance(settings, dict) or settings.get("format") != SETTINGS_FORMAT:
        raise CleanError(f"settings {path} are not of format {SETTINGS_FORMAT}")
    if triangles is not None:
        settings["triangleBudget"] = triangles
    for key in ("triangleBudget", "maxJoints", "influencesPerVertex", "maxTextureSide"):
        value = settings.get(key)
        if isinstance(value, bool) or not isinstance(value, int) or value < 1:
            raise CleanError(f"settings {key} must be a positive integer")
    if not isinstance(settings.get("gltf"), dict):
        raise CleanError("settings gltf must be an object")
    _check_collision(settings, collision_parts)
    return settings


def _check_collision(settings, parts):
    collision = settings.get("collision")
    if not isinstance(collision, dict):
        raise CleanError("settings collision must be an object")
    if parts is not None:
        collision["parts"] = parts
    bounds = {"parts": (0, blender_collision.MAX_PARTS),
              "vertices": (blender_collision.MIN_VERTICES, blender_collision.MAX_VERTICES)}
    for key, (low, high) in bounds.items():
        value = collision.get(key)
        if isinstance(value, bool) or not isinstance(value, int) or not low <= value <= high:
            raise CleanError(f"settings collision {key} must be an integer from {low} to {high}")
    concavity = collision.get("concavity")
    if isinstance(concavity, bool) or not isinstance(concavity, (int, float)) or not 0 < concavity <= 1:
        raise CleanError("settings collision concavity must be a number above 0 and at most 1")


def _data_of(kind):
    return list(getattr(bpy.data, kind))


def _triangles_of(obj):
    mesh = obj.data
    mesh.calc_loop_triangles()
    return len(mesh.loop_triangles)


def _evaluated_triangles(obj):
    evaluated = obj.evaluated_get(bpy.context.evaluated_depsgraph_get())
    mesh = evaluated.to_mesh()
    try:
        mesh.calc_loop_triangles()
        return len(mesh.loop_triangles)
    finally:
        evaluated.to_mesh_clear()


def _context_of(obj):
    return bpy.context.temp_override(object=obj, active_object=obj, selected_objects=[obj], selected_editable_objects=[obj])


def _decimate(meshes, budget):
    """One collapse ratio over every mesh that is big enough, measured on the evaluated meshes and corrected, then applied before
    the armature modifier acts. Returns nothing: the report counts the triangles itself."""
    sizes = {obj: _triangles_of(obj) for obj in meshes}
    total = sum(sizes.values())
    if total <= budget:
        return
    targets = [obj for obj in meshes if sizes[obj] >= MIN_MESH_TRIANGLES]
    if not targets:
        return
    fixed = total - sum(sizes[obj] for obj in targets)
    pool = total - fixed
    ratio = min(1.0, max(MIN_RATIO, (budget * RATIO_AIM - fixed) / pool))
    modifiers = []
    for obj in targets:
        if obj.data.users > 1:
            obj.data = obj.data.copy()
        modifier = obj.modifiers.new("ArtgenDecimate", "DECIMATE")
        modifier.decimate_type = "COLLAPSE"
        modifier.use_collapse_triangulate = True
        with _context_of(obj):
            bpy.ops.object.modifier_move_to_index(modifier=modifier.name, index=0)
        modifiers.append((obj, modifier))
    for round_index in range(RATIO_ROUNDS):
        for _obj, modifier in modifiers:
            modifier.ratio = ratio
        bpy.context.view_layer.update()
        measured = fixed + sum(_evaluated_triangles(obj) for obj, _modifier in modifiers)
        share = measured - fixed
        if budget * BAND_LOW <= measured <= budget or share <= 0 or round_index + 1 == RATIO_ROUNDS:
            break
        ratio = min(1.0, max(MIN_RATIO, ratio * (budget * RATIO_AIM - fixed) / share))
    for obj, modifier in modifiers:
        with _context_of(obj):
            bpy.ops.object.modifier_apply(modifier=modifier.name)


def _drop_shape_keys(meshes):
    """A Decimate modifier cannot be applied over shape keys, and the engine only warns about morph targets."""
    dropped = 0
    for obj in meshes:
        if obj.data.shape_keys:
            dropped += len(obj.data.shape_keys.key_blocks)
            with _context_of(obj):
                bpy.ops.object.shape_key_remove(all=True)
    return dropped


def images_of(objects):
    """The images the materials of the objects name, each once."""
    images = []
    for obj in objects:
        for slot in obj.material_slots:
            tree = slot.material.node_tree if slot.material else None
            for node in tree.nodes if tree else ():
                if node.type == "TEX_IMAGE" and node.image and node.image not in images:
                    images.append(node.image)
    return images


def _limit_images(images, side):
    """Scales an image whose side is over `side`, keeping its aspect. The exporter encodes an image again only when it is
    dirty, and a change of size does not make it so, so the image is marked by hand."""
    scaled = 0
    for image in images:
        width, height = image.size
        longest = max(width, height)
        if longest <= side:
            continue
        image.scale(max(1, width * side // longest), max(1, height * side // longest))
        image.update()
        image.pixels[0] = image.pixels[0]
        scaled += 1
    return scaled


def _deform_names(armature):
    return {bone.name for bone in armature.data.bones if bone.use_deform}


def _bound_meshes(armature, meshes):
    return [obj for obj in meshes if any(m.type == "ARMATURE" and m.object == armature for m in obj.modifiers)]


def _weights_of(armature, bound):
    """The total weight of each deform bone over the meshes bound to the armature, and the most influences one vertex has."""
    names = _deform_names(armature)
    totals = dict.fromkeys(names, 0.0)
    most = 0
    for obj in bound:
        groups = [group.name for group in obj.vertex_groups]
        for vertex in obj.data.vertices:
            count = 0
            for entry in vertex.groups:
                name = groups[entry.group]
                if name in totals and entry.weight > 0.0:
                    totals[name] += entry.weight
                    count += 1
            most = max(most, count)
    return totals, most


def _depth(bone):
    depth = 0
    while bone.parent is not None:
        bone = bone.parent
        depth += 1
    return depth


def _choose_bones_to_drop(armature, totals, max_joints):
    """The deform bones that leave: the ones with the least weight first (deeper ones before shallower on a tie), each into its
    nearest ancestor that stays. A bone with no deform ancestor cannot be merged and stays."""
    bones = armature.data.bones
    deform = set(totals)
    weight = dict(totals)
    dropped = []
    while len(deform) > max_joints:
        candidates = [name for name in deform if _nearest_alive(bones[name], deform) is not None]
        if not candidates:
            raise CleanError(f"{armature.name} keeps {len(deform)} joints: bones with no parent cannot be merged")
        name = min(candidates, key=lambda n: (weight[n], -_depth(bones[n]), n))
        parent = _nearest_alive(bones[name], deform)
        weight[parent.name] += weight[name]
        deform.discard(name)
        dropped.append(name)
    return dropped


def _nearest_alive(bone, alive):
    parent = bone.parent
    while parent is not None and parent.name not in alive:
        parent = parent.parent
    return parent


def _merge_dropped(armature, bound, dropped):
    """Adds the weights of each dropped bone to the group of its nearest kept ancestor, deletes the dropped groups and makes the
    bones non-deform, so that the exporter leaves them out."""
    bones = armature.data.bones
    gone = set(dropped)
    kept_parent = {}
    for name in dropped:
        parent = bones[name].parent
        while parent is not None and (parent.name in gone or not parent.use_deform):
            parent = parent.parent
        kept_parent[name] = parent.name
    for obj in bound:
        names = [group.name for group in obj.vertex_groups]
        moves = []
        for vertex in obj.data.vertices:
            for entry in vertex.groups:
                name = names[entry.group]
                if name in kept_parent:
                    moves.append((vertex.index, kept_parent[name], entry.weight))
        for index, target, weight in moves:
            group = obj.vertex_groups.get(target) or obj.vertex_groups.new(name=target)
            group.add([index], weight, "ADD")
        for name in dropped:
            group = obj.vertex_groups.get(name)
            if group:
                obj.vertex_groups.remove(group)
    for name in dropped:
        bones[name].use_deform = False


def _limit_influences(bound, limit):
    """At most `limit` influences per vertex, weights summing to 1: the exporter writes JOINTS_0 only, and the engine loses the
    influences of a second set."""
    for obj in bound:
        # The operators pass over a mesh that is not selected, without a word.
        obj.select_set(True)
        with _context_of(obj):
            bpy.ops.object.vertex_group_limit_total(group_select_mode=DEFORM_GROUPS, limit=limit)
            bpy.ops.object.vertex_group_normalize_all(group_select_mode=DEFORM_GROUPS, lock_active=False)


def _reduce_skins(armatures, meshes, settings):
    before = after = most = 0
    for armature in armatures:
        bound = _bound_meshes(armature, meshes)
        totals, influences = _weights_of(armature, bound)
        before += len(totals)
        most = max(most, influences)
        dropped = _choose_bones_to_drop(armature, totals, settings["maxJoints"])
        if dropped:
            _merge_dropped(armature, bound, dropped)
        after += len(totals) - len(dropped)
        _limit_influences(bound, settings["influencesPerVertex"])
    return {"before": before, "after": after}, most


def _bounds_of(meshes):
    """The box of the meshes in the glTF's axes (Y up), as the engine sees the file."""
    low = [float("inf")] * 3
    high = [float("-inf")] * 3
    for obj in meshes:
        for corner in obj.bound_box:
            x, y, z = obj.matrix_world @ Vector(corner)
            point = (x, z, -y)
            low = [min(a, b) for a, b in zip(low, point)]
            high = [max(a, b) for a, b in zip(high, point)]
    if not meshes:
        return {"min": [0.0] * 3, "max": [0.0] * 3, "size": [0.0] * 3}
    return {
        "min": [round(v, 4) for v in low],
        "max": [round(v, 4) for v in high],
        "size": [round(b - a, 4) for a, b in zip(low, high)],
    }


def _selected(objects):
    for obj in bpy.context.view_layer.objects:
        obj.select_set(obj in objects)


@contextlib.contextmanager
def _keeping_the_session():
    """Removes the data made inside the block, so that a live scene of a Blender session is left as it was."""
    before = {kind: set(_data_of(kind)) for kind in DATA_KINDS}
    try:
        yield
    finally:
        for kind in DATA_KINDS:
            collection = getattr(bpy.data, kind)
            for item in _data_of(kind):
                if item not in before[kind]:
                    collection.remove(item)


def clean(input, output, triangles=None, settings=None, collision_parts=None):
    """Cleans the `.glb` at `input` into `output` and returns the report (the object of the ARTGEN_CLEAN line). Only what this
    call imports is touched and removed again, so a live scene of a Blender session is left as it was. Raises CleanError."""
    settings = load_settings(settings, triangles, collision_parts)
    input = Path(input)
    output = Path(output)
    if not input.is_file():
        raise CleanError(f"{input} is not a file")
    with _keeping_the_session():
        return _clean_imported(input, output, settings)


def _clean_imported(input, output, settings):
    existing = set(bpy.data.objects)
    if "FINISHED" not in import_gltf(input):
        raise CleanError(f"Blender could not import {input.name}")
    objects = [obj for obj in bpy.data.objects if obj not in existing]
    meshes = [obj for obj in objects if obj.type == "MESH" and not is_part(obj)]
    # Parts somebody made are exported as they came
    authored = [obj for obj in objects if is_part(obj)]
    armatures = [obj for obj in objects if obj.type == "ARMATURE"]
    if not meshes:
        raise CleanError(f"{input.name} holds no mesh")

    triangles_before = sum(_triangles_of(obj) for obj in meshes)
    images = images_of(meshes)
    side_before = max((max(image.size) for image in images), default=0)
    shape_keys = _drop_shape_keys(meshes)
    joints, influences = _reduce_skins(armatures, meshes, settings)
    _decimate(meshes, settings["triangleBudget"])
    scaled = _limit_images(images, settings["maxTextureSide"])

    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as folder:
        exported = Path(folder) / "clean.glb"
        _export(objects, exported, settings)
        parts = authored
        if not authored and settings["collision"]["parts"]:
            parts = blender_collision.make_parts(exported, folder, _model_name(input), settings["collision"])
            if parts:
                _export(objects + parts, exported, settings)
        output.write_bytes(exported.read_bytes())

    return {
        "ok": True,
        "blender": bpy.app.version_string,
        "settings": settings,
        "triangles": {"before": triangles_before, "after": sum(_triangles_of(obj) for obj in meshes)},
        "joints": joints,
        "mostInfluencesBefore": influences,
        "images": {
            "count": len(images),
            "scaled": scaled,
            "maxSide": {"before": side_before, "after": max((max(image.size) for image in images), default=0)},
        },
        "shapeKeysDropped": shape_keys,
        "collision": _collision_report(parts, bool(authored), settings["collision"]["parts"]),
        "bounds": _bounds_of(meshes),
    }


def _export(objects, path, settings):
    _selected(set(objects))
    arguments = dict(settings["gltf"], export_influence_nb=settings["influencesPerVertex"], export_all_influences=False)
    if "FINISHED" not in bpy.ops.export_scene.gltf(filepath=str(path), use_selection=True, **arguments):
        raise CleanError("Blender could not export the model")


def _model_name(input):
    """The `<name>` of the parts: the file's stem, a generator's raw file without its mark."""
    return re.sub(r"[^A-Za-z0-9_-]+", "_", input.stem.removesuffix(".raw"))


def _collision_report(parts, kept, asked):
    report = {"parts": len(parts), "vertices": sum(len(obj.data.vertices) for obj in parts), "kept": kept}
    if not parts:
        report["reason"] = (f"the model has no part at least {blender_collision.MIN_THICKNESS:g} m thick" if asked
                            else "no parts were asked for")
    return report


class _Parser(argparse.ArgumentParser):
    def error(self, message):
        raise CleanError(message)


def main(argv=None):
    """The headless entry: arguments after `--`, one report line, exit code 0, or the `ok: false` line and 1."""
    argv = list(sys.argv[sys.argv.index("--") + 1 :]) if argv is None else argv
    try:
        parser = _Parser(prog="blender_clean.py", exit_on_error=False)
        parser.add_argument("--input", required=True)
        parser.add_argument("--output", required=True)
        parser.add_argument("--triangles", type=int)
        parser.add_argument("--settings")
        parser.add_argument("--collision-parts", type=int)
        arguments = parser.parse_args(argv)
        report = clean(arguments.input, arguments.output, arguments.triangles, arguments.settings, arguments.collision_parts)
        code = 0
    except CleanError as error:
        report, code = {"ok": False, "error": str(error)}, 1
    except Exception as error:  # Blender's own errors (a file it cannot read) are a sentence of the report too
        report, code = {"ok": False, "error": f"{type(error).__name__}: {error}"}, 1
    print(REPORT_PREFIX + json.dumps(report, separators=(",", ":")), flush=True)
    sys.exit(code)


# Only as the script Blender runs: blender_rig.py (under the same kind of arguments) and blender_live.py import this module
if __name__ == "__main__" and "--" in sys.argv and "--input" in sys.argv[sys.argv.index("--") :]:
    main()
