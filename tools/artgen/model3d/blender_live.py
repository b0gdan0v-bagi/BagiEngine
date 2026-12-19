"""
The live link of a `.blend` to a model of a game (tools/artgen/model3d/CLAUDE.md, "Live link"), run inside Blender. A Blender MCP
session loads this file by its path and calls `link()` and `publish()`. The export has the `gltf` settings of export_settings.json
and nothing else of the cleanup; blender_publish.py has the engine judge it and replaces the game's file.
"""

import sys
import tempfile
from contextlib import contextmanager
from pathlib import Path

import bpy

MODEL3D = Path(__file__).resolve().parent
# At the end, so that nothing of the person's Blender is shadowed
for folder in (MODEL3D.parent, MODEL3D):
    if str(folder) not in sys.path:
        sys.path.append(str(folder))

import blender_clean  # noqa: E402
import blender_publish  # noqa: E402

# Custom properties of the scene, so that a .blend holds its link without this script and without a path of one machine
GAME_PROPERTY = "bagi_game"
MODEL_PROPERTY = "bagi_model"
COLLECTION_PROPERTY = "bagi_collection"


def linked(scene):
    """(game, model, collection or "") of a linked scene, None of any other."""
    game, model = scene.get(GAME_PROPERTY), scene.get(MODEL_PROPERTY)
    return (game, model, scene.get(COLLECTION_PROPERTY, "")) if game and model else None


def link(game_root, target, collection=None):
    """Links the current scene to the model `target` (`assets/.../<name>.glb`, which need not exist yet) of the game at
    `game_root`: what is exported is `collection`, else what is visible. The `.blend` keeps the link once it is saved, and
    local.json the folder of the game. Raises blender_publish.PublishError."""
    target = blender_publish.check_target(target)
    blender_publish.resolve_target(game_root, target)
    if collection and collection not in bpy.data.collections:
        raise blender_publish.PublishError(f"there is no collection '{collection}' in this file")
    name = blender_publish.remember_game_root(game_root)
    scene = bpy.context.scene
    scene[GAME_PROPERTY] = name
    scene[MODEL_PROPERTY] = target
    scene[COLLECTION_PROPERTY] = collection or ""
    return {"game": name, "model": target, "collection": collection or ""}


def publish():
    """Exports the current scene and replaces the model it is linked to: {"ok": True, "path", "metrics", "warnings"}, else
    {"ok": False, "error": "<one sentence>"} with the game's file as it was. Nothing is raised, and the selection, the mode and
    the frame stay the person's."""
    scene = bpy.context.scene
    link_of_scene = linked(scene)
    if link_of_scene is None:
        return blender_publish.failed("this scene is not linked to a model of a game")
    game, target, collection = link_of_scene
    try:
        settings = blender_clean.load_settings()
        folder = blender_publish.game_root(game)
        if collection and collection not in bpy.data.collections:
            raise blender_publish.PublishError(f"the linked collection '{collection}' is not in this file: link the model again")
        with tempfile.TemporaryDirectory() as temporary:
            exported = Path(temporary) / "export.glb"
            with _object_mode():
                _export(exported, settings, collection)
                meshes = _exported_meshes(collection)
            result = blender_publish.publish(exported, folder, target)
    except (blender_publish.PublishError, blender_clean.CleanError) as error:
        return blender_publish.failed(str(error))
    except Exception as error:  # Blender's own errors are the sentence of the answer too
        return blender_publish.failed(f"Blender could not export the model: {type(error).__name__}: {error}")
    if result["ok"]:
        result["warnings"] += _budget_warnings(result["metrics"], meshes, settings)
    return result


@contextmanager
def _object_mode():
    """The exporter reads the mesh data, which edit mode writes only on leaving it, and moves the frame."""
    scene = bpy.context.scene
    active = bpy.context.view_layer.objects.active
    mode = active.mode if active else "OBJECT"
    frame = (scene.frame_current, scene.frame_subframe)
    if mode != "OBJECT":
        bpy.ops.object.mode_set(mode="OBJECT")
    try:
        yield
    finally:
        if (scene.frame_current, scene.frame_subframe) != frame:
            scene.frame_set(frame[0], subframe=frame[1])
        if mode != "OBJECT":
            bpy.context.view_layer.objects.active = active
            bpy.ops.object.mode_set(mode=mode)


def _export(path, settings, collection):
    operator = bpy.ops.export_scene.gltf
    known = operator.get_rna_type().properties.keys()
    arguments = {key: value for key, value in settings["gltf"].items() if key in known}
    arguments |= {"export_influence_nb": settings["influencesPerVertex"], "export_all_influences": False, "use_active_scene": True}
    # A linked collection is exported whole, its hidden objects too
    if collection:
        arguments["collection"] = collection
    else:
        arguments["use_visible"] = True
    if "FINISHED" not in operator(filepath=str(path), **arguments):
        raise blender_publish.PublishError("Blender could not export the model")


def _exported_meshes(collection):
    objects = bpy.data.collections[collection].all_objects if collection else [o for o in bpy.context.view_layer.objects if o.visible_get()]
    return [obj for obj in objects if obj.type == "MESH"]


def _budget_warnings(metrics, meshes, settings):
    """What the cleanup would have cut down. A publish changes no shape and no image, so it only says so."""
    warnings = []
    triangles, budget = metrics.get("triangles", 0), settings["triangleBudget"]
    if triangles > budget:
        warnings.append(f"{triangles} triangles, over the budget of {budget}: nothing was decimated")
    side = settings["maxTextureSide"]
    for image in blender_clean.images_of(meshes):
        width, height = image.size
        if max(width, height) > side:
            warnings.append(f"image '{image.name}' is {width} x {height}, over {side} a side: it was not scaled")
    return warnings
