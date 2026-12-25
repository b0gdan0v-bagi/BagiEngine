"""
Exports a level laid out in Blender as the model of each piece and a layout of their places (tools/artgen/model3d/CLAUDE.md, "Level
layout"), run inside Blender:

    blender --background <file.blend> --python blender_level.py -- --app <root> [--name N] [--update-models]

A Blender MCP session loads this file by its path and calls `export_level()`. The `.blend` is never saved.
"""

import argparse
import json
import sys
import tempfile
from pathlib import Path

import bpy
from mathutils import Matrix

MODEL3D = Path(__file__).resolve().parent
# At the end, so that nothing of the person's Blender is shadowed
for folder in (MODEL3D.parent, MODEL3D):
    if str(folder) not in sys.path:
        sys.path.append(str(folder))

import artgen_model  # noqa: E402
import blender_clean  # noqa: E402
import blender_live  # noqa: E402
import blender_publish  # noqa: E402
import level_layout  # noqa: E402
from collision_names import is_part  # noqa: E402

REPORT_PREFIX = "BAGI_LEVEL "
# Objects that draw something and are no mesh: they are not pieces, and the person has to hear of it
OTHER_GEOMETRY = frozenset(("CURVE", "CURVES", "FONT", "GREASEPENCIL", "META", "POINTCLOUD", "SURFACE", "VOLUME"))
# The exporter's lighting mode that writes a light's strength without physical units, which the engine takes as is
UNITLESS_LIGHTING = "COMPAT"
# Members of a modifier that say nothing about the shape it makes
MODIFIER_LABELS = frozenset(("name", "is_active", "persistent_uid", "show_expanded", "show_in_editmode", "show_on_cage", "use_pin_to_last"))


class _Piece:
    """What becomes one model: an instanced collection, or the mesh data of placed objects."""

    def __init__(self, source):
        self.source = source
        self.collection = source if isinstance(source, bpy.types.Collection) else None
        self.kind = "collection" if self.collection else "mesh"
        self.objects = []
        # What the places name; a piece that is refused gets a name no model file has
        self.model = source.name
        self.refused = False


def export_level(app_root, name=None, update_models=False):
    """Writes the pieces of the current scene and its layout into the app at `app_root`: {"ok": True, "layout", "written", "kept",
    "problems"}, else {"ok": False, "error": "<one sentence>", ...}. `name` is the layout's, the `.blend`'s file without one. A model that
    is there already is in `kept` unless `update_models`. Nothing is raised; the selection, the mode and the scene stay the person's."""
    report = {"written": [], "kept": [], "problems": []}
    try:
        layout = _export_level(app_root, name, update_models, report)
    except (blender_publish.PublishError, blender_clean.CleanError, level_layout.LayoutError) as error:
        return blender_publish.failed(str(error)) | report
    except Exception as error:  # Blender's own errors are the sentence of the answer too
        return blender_publish.failed(f"Blender could not export the level: {type(error).__name__}: {error}") | report
    return {"ok": True, "layout": layout} | report


def _export_level(app_root, name, update_models, report):
    name = name or Path(bpy.data.filepath).stem
    if not name:
        raise level_layout.LayoutError("this .blend has no file yet: give the layout a name")
    if problem := level_layout.name_problem(name):
        raise level_layout.LayoutError(f"'{name}' cannot name the layout: {problem}")
    target = f"{level_layout.LAYOUTS_FOLDER}/{name}{artgen_model.MODEL_SUFFIX}"
    blender_publish.resolve_target(app_root, target)
    settings = blender_clean.load_settings()
    with blender_live.object_mode(), tempfile.TemporaryDirectory() as temporary:
        visible = sorted((obj for obj in bpy.context.view_layer.objects if obj.visible_get()), key=lambda obj: obj.name)
        loose = [obj for obj in visible if is_part(obj)]
        report["problems"] += [f"'{obj.name}' is a collision part by itself, which is no place: put it into the collection of its piece"
                               for obj in loose]
        visible = [obj for obj in visible if not is_part(obj)]
        pieces = _pieces(visible, report["problems"])
        for piece in pieces:
            if not piece.refused:
                _write_model(Path(temporary), settings, piece, app_root, update_models, report)
        exported = Path(temporary) / "layout.glb"
        _export_layout(exported, settings, [obj for piece in pieces if piece.collection for obj in piece.objects], loose)
        models = {obj.name: piece.model for piece in pieces for obj in piece.objects}
        stripped = Path(temporary) / "stripped.glb"
        stripped.write_bytes(level_layout.strip_layout(exported.read_bytes(), models))
        result = blender_publish.publish(stripped, app_root, target, triangles_required=False)
    if not result["ok"]:
        raise blender_publish.PublishError(result["error"])
    return result["path"]


def _piece_source(obj):
    if obj.type == "EMPTY" and obj.instance_type == "COLLECTION" and obj.instance_collection:
        return obj.instance_collection
    return obj.data if obj.type == "MESH" else None


def _pieces(objects, problems):
    """The pieces that `objects` place, collections first. A piece that cannot be a file of its own name gets a `model` no file can have,
    so that its places never take the model of another piece."""
    found = {}
    for obj in objects:
        source = _piece_source(obj)
        if source is not None:
            found.setdefault(source, _Piece(source)).objects.append(obj)
        elif obj.type in OTHER_GEOMETRY:
            problems.append(f"'{obj.name}' is a {obj.type.lower()} object, which is no piece: convert it to a mesh")
        elif obj.type == "ARMATURE":
            problems.append(f"'{obj.name}' is an armature, which is no part of a level")
        elif obj.type == "LIGHT" and obj.data.type == "AREA":
            problems.append(f"'{obj.name}' is an area light, which glTF cannot hold: only its place is in the layout")
    pieces = sorted(found.values(), key=lambda piece: (piece.collection is None, piece.source.name))
    taken = {}
    for piece in pieces:
        name = piece.source.name
        if piece.collection:
            problems.extend(f"'{obj.name}' is a {obj.type.lower()} in the collection '{name}', which is in neither its model nor the layout"
                            for obj in piece.collection.all_objects if obj.type in ("LIGHT", "CAMERA"))
        problem = level_layout.name_problem(name)
        # Some file systems take two letter cases for one name
        if problem is None and (other := taken.setdefault(name.casefold(), piece)) is not piece:
            problem = f"the {other.kind} '{other.source.name}' takes the same file name"
        if problem:
            problems.append(f"the {piece.kind} '{name}' is not exported: {problem}")
            piece.model, piece.refused = f"{name} (not exported)", True
        elif not piece.collection and len({_modifiers(obj) for obj in piece.objects}) > 1:
            problems.append(f"the places of the mesh '{name}' have different modifiers: the model has those of '{piece.objects[0].name}'")
    return pieces


def _plain(value):
    """A modifier's value in a form that two equal settings compare equal in."""
    if isinstance(value, (set, frozenset)):
        return tuple(sorted(value))
    if isinstance(value, bpy.types.ID):
        return value.name_full
    if hasattr(value, "__len__") and not isinstance(value, str):
        return tuple(_plain(item) for item in value)
    return value


def _settings(struct):
    return tuple(
        (item.identifier, _plain(getattr(struct, item.identifier)))
        for item in struct.bl_rna.properties
        if not item.is_readonly and item.identifier not in MODIFIER_LABELS
    )


def _node_inputs(modifier):
    """What the person set on the inputs of a geometry nodes modifier, which are no settings of the modifier itself."""
    inputs = getattr(getattr(modifier, "properties", None), "inputs", None)
    if inputs is not None:
        return tuple((item.identifier, _settings(getattr(inputs, item.identifier))) for item in inputs.bl_rna.properties if item.type == "POINTER")
    # An older Blender keeps them in custom properties, which other modifiers refuse to list
    try:
        return tuple((key, str(_plain(modifier[key]))) for key in sorted(modifier.keys()))
    except TypeError:
        return ()


def _modifiers(obj):
    return tuple((modifier.type, _settings(modifier), _node_inputs(modifier)) for modifier in obj.modifiers)


def _write_model(temporary, settings, piece, app_root, update_models, report):
    target = f"{level_layout.MODELS_FOLDER}/{piece.model}{artgen_model.MODEL_SUFFIX}"
    destination = blender_publish.resolve_target(app_root, target)
    if destination.is_file() and not update_models:
        report["kept"].append(str(destination))
        return
    exported = temporary / "piece.glb"
    _export_piece(exported, settings, piece)
    result = blender_publish.publish(exported, app_root, target)
    if not result["ok"]:
        report["problems"].append(f"the {piece.kind} '{piece.model}' is not written: {result['error']}")
        return
    report["written"].append(result["path"])
    report["problems"] += [f"{piece.model}: {warning}" for warning in result["warnings"]]


def _at_origin(obj):
    """A copy of a placed object, with its modifiers, that stands where its mesh data says."""
    copy = obj.copy()
    copy.parent = None
    copy.constraints.clear()
    copy.animation_data_clear()
    copy.matrix_world = Matrix.Identity(4)
    return copy


def _export_piece(path, settings, piece):
    """Exports the piece alone, at its own origin, from a scene made for it: an instance of a collection there has the collection's
    instance offset taken out."""
    scene = bpy.data.scenes.new("bagi_piece")
    made = None
    try:
        if piece.collection:
            made = bpy.data.objects.new(piece.model, None)
            made.instance_type = "COLLECTION"
            made.instance_collection = piece.collection
        else:
            made = _at_origin(piece.objects[0])
        scene.collection.objects.link(made)
        with bpy.context.temp_override(scene=scene, view_layer=scene.view_layers[0]):
            blender_live.export_glb(path, settings, export_apply=True)
    finally:
        if made is not None:
            bpy.data.objects.remove(made)
        bpy.data.scenes.remove(scene)


def _export_layout(path, settings, instances, hidden):
    """Exports the visible scene with its cameras and lights, `hidden` left out. `instances` draw nothing meanwhile: the exporter would
    write what they instance as their children, and move their own transform by the collection's offset."""
    lighting = bpy.ops.export_scene.gltf.get_rna_type().properties.get("export_import_convert_lighting_mode")
    if lighting is None or UNITLESS_LIGHTING not in lighting.enum_items.keys():
        raise level_layout.LayoutError("the glTF exporter of this Blender has no unitless lighting mode")
    # Hiding deselects, and the person's selection stays theirs
    selected = [obj for obj in hidden if obj.select_get()]
    try:
        for obj in instances:
            obj.instance_type = "NONE"
        for obj in hidden:
            obj.hide_set(True)
        blender_live.export_glb(
            path,
            settings,
            use_visible=True,
            export_cameras=True,
            export_lights=True,
            export_import_convert_lighting_mode=UNITLESS_LIGHTING,
            export_animations=False,
            export_skins=False,
            export_materials="NONE",
        )
    finally:
        for obj in instances:
            obj.instance_type = "COLLECTION"
        for obj in hidden:
            obj.hide_set(False)
        for obj in selected:
            obj.select_set(True)


def main(argv):
    parser = argparse.ArgumentParser(prog="blender_level.py", description="Writes the pieces and the layout of a level into an app.")
    parser.add_argument("--app", required=True, help="the folder of the app, which holds assets/")
    parser.add_argument("--name", help="of the layout; without it, of the .blend")
    parser.add_argument("--update-models", action="store_true", help="write over the model files that are there")
    arguments = parser.parse_args(argv)
    report = export_level(arguments.app, arguments.name, arguments.update_models)
    for problem in report["problems"]:
        print(f"Bagi: {problem}")
    print(f"Bagi: {report['layout'] if report['ok'] else report['error']}")
    print(REPORT_PREFIX + json.dumps(report, separators=(",", ":")), flush=True)
    sys.exit(0 if report["ok"] else 1)


if __name__ == "__main__" and "--" in sys.argv:
    main(sys.argv[sys.argv.index("--") + 1 :])
