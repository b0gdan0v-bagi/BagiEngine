"""
The live link of a `.blend` to a model of an app (tools/artgen/model3d/CLAUDE.md, "Live link"), run inside Blender:

    blender --background --python blender_live.py -- --install      # every later Blender loads this file from this checkout
    blender --background --python blender_live.py -- --uninstall

Installed, it gives the "Bagi" panel of the 3D view and export on save. A Blender MCP session calls `link()` and `publish()` of the
installed module (`sys.modules["bagi_blender_live"]`, tools/control/guide/blender.md). A load by path makes a second module with its
own results, so it is only for a Blender without the install and for the tests. The export has the `gltf` settings of
export_settings.json and nothing else of the cleanup; blender_publish.py has the engine judge it and replaces the app's file, and blend_source.py records the `.blend` beside it.
"""

import sys
import tempfile
import textwrap
from contextlib import contextmanager
from pathlib import Path

import bpy
from bpy.app.handlers import persistent

MODEL3D = Path(__file__).resolve().parent
# At the end, so that nothing of the person's Blender is shadowed
for folder in (MODEL3D.parent, MODEL3D):
    if str(folder) not in sys.path:
        sys.path.append(str(folder))

import blend_source  # noqa: E402
import blender_clean  # noqa: E402
import blender_publish  # noqa: E402
from collision_names import is_part  # noqa: E402

# Custom properties of the scene, so that a .blend holds its link without this script and without a path of one machine
APP_PROPERTY = "bagi_game"
MODEL_PROPERTY = "bagi_model"
COLLECTION_PROPERTY = "bagi_collection"
# A registered property of the scene ("Export on save"), so it exists only where this script is registered
LIVE_PROPERTY = "bagi_live"
STARTUP_FILE = "bagi_live_startup.py"
PANEL_TEXT_WIDTH = 40
POPUP_TEXT_WIDTH = 80

# What Blender imports from its startup folder: this file stays in the checkout, so an update of the engine updates the panel
STARTUP_STUB = """\
# Written by `blender_live.py -- --install` of BagiEngine and removed by `-- --uninstall`.
import importlib.util
import sys
from pathlib import Path

SCRIPT = Path({script})
MODULE = "bagi_blender_live"


def register():
    if not SCRIPT.is_file():
        print(f"Bagi: {{SCRIPT}} is gone: run its --install again from the engine checkout")
        return
    spec = importlib.util.spec_from_file_location(MODULE, SCRIPT)
    module = importlib.util.module_from_spec(spec)
    sys.modules[MODULE] = module
    spec.loader.exec_module(module)
    module.register()


def unregister():
    module = sys.modules.pop(MODULE, None)
    if module:
        module.unregister()
"""

# The last publish of each scene of each file, for the panel. Not a property of the scene: a save would leave the file modified
_results = {}


def linked(scene):
    """(app, model, collection or "") of a linked scene, None of any other."""
    app, model = scene.get(APP_PROPERTY), scene.get(MODEL_PROPERTY)
    return (app, model, scene.get(COLLECTION_PROPERTY, "")) if app and model else None


def link(app_root, target, collection=None):
    """Links the current scene to the model `target` (`assets/.../<name>.glb`, which need not exist yet) of the app at
    `app_root`: what is exported is `collection`, else what is visible. The `.blend` keeps the link once it is saved, and
    local.json the folder of the app. Raises blender_publish.PublishError."""
    target = blender_publish.check_target(target)
    blender_publish.resolve_target(app_root, target)
    if collection and collection not in bpy.data.collections:
        raise blender_publish.PublishError(f"there is no collection '{collection}' in this file")
    name = blender_publish.remember_app_root(app_root)
    scene = bpy.context.scene
    scene[APP_PROPERTY] = name
    scene[MODEL_PROPERTY] = target
    scene[COLLECTION_PROPERTY] = collection or ""
    return {"game": name, "model": target, "collection": collection or ""}


def _result_key(scene):
    return (bpy.data.filepath, scene.name)


def publish(saved=False):
    """Exports the current scene and replaces the model it is linked to: {"ok": True, "path", "metrics", "warnings"}, else
    {"ok": False, "error": "<one sentence>"} with the app's file as it was. Nothing is raised, and the selection, the mode and
    the frame stay the person's. `saved` says the .blend was just written, where Blender's flag may still say otherwise."""
    scene = bpy.context.scene
    result = _results[_result_key(scene)] = _publish(scene, saved)
    print(f"Bagi: {result['path'] if result['ok'] else result['error']}")
    for warning in result.get("warnings", []):
        print(f"Bagi: warning: {warning}")
    return result


def _publish(scene, saved):
    # Read before anything here touches the scene
    unsaved = not saved and bpy.data.is_dirty
    link_of_scene = linked(scene)
    if link_of_scene is None:
        return blender_publish.failed("this scene is not linked to a model of an app")
    app, target, collection = link_of_scene
    try:
        settings = blender_clean.load_settings()
        folder = blender_publish.app_root(app)
        if collection and collection not in bpy.data.collections:
            raise blender_publish.PublishError(f"the linked collection '{collection}' is not in this file: link the model again")
        with tempfile.TemporaryDirectory() as temporary:
            exported = Path(temporary) / "export.glb"
            with object_mode():
                # A linked collection is exported whole, its hidden objects too
                arguments = export_glb(exported, settings, **({"collection": collection} if collection else {"use_visible": True}))
                meshes = _exported_meshes(collection)
            result = blender_publish.publish(exported, folder, target)
    except (blender_publish.PublishError, blender_clean.CleanError) as error:
        return blender_publish.failed(str(error))
    except Exception as error:  # Blender's own errors are the sentence of the answer too
        return blender_publish.failed(f"Blender could not export the model: {type(error).__name__}: {error}")
    if result["ok"]:
        result["warnings"] += _budget_warnings(result["metrics"], meshes, settings)
        export = {"blender": bpy.app.version_string, "collection": collection, "arguments": arguments}
        result["warnings"] += blend_source.record(result["path"], bpy.data.filepath, export, unsaved)
    return result


@contextmanager
def object_mode():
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


def export_glb(path, settings, **overrides):
    """Exports the scene in context with `gltf` of the settings and the influences of the cleanup, `overrides` last. A setting that the
    exporter of this Blender lacks is left out; an override it lacks is an error, since it says what is exported. Raises
    blender_publish.PublishError."""
    operator = bpy.ops.export_scene.gltf
    known = operator.get_rna_type().properties.keys()
    arguments = {key: value for key, value in settings["gltf"].items() if key in known}
    arguments |= {"export_influence_nb": settings["influencesPerVertex"], "export_all_influences": False, "use_active_scene": True}
    arguments |= overrides
    if "FINISHED" not in operator(filepath=str(path), **arguments):
        raise blender_publish.PublishError("Blender could not export the model")
    return arguments


def _exported_meshes(collection):
    objects = bpy.data.collections[collection].all_objects if collection else [o for o in bpy.context.view_layer.objects if o.visible_get()]
    return [obj for obj in objects if obj.type == "MESH" and not is_part(obj)]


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


class BAGI_OT_link(bpy.types.Operator):
    bl_idname = "bagi.link"
    bl_label = "Link to an app model"
    bl_description = "Choose the .glb under an app's assets/ that this scene is exported to; a new name may be typed"
    # An undo step is what marks the .blend as changed, so that the link gets saved
    bl_options = {"UNDO"}

    filepath: bpy.props.StringProperty(subtype="FILE_PATH")
    filter_glob: bpy.props.StringProperty(default="*.glb", options={"HIDDEN"})
    collection: bpy.props.StringProperty(name="Collection", description="Export this collection only; empty exports what is visible")

    def invoke(self, context, event):
        current = linked(context.scene)
        # Blender keeps an operator's values of its last run, which may be of another file
        self.collection = ""
        if current:
            app, model, self.collection = current
            try:
                self.filepath = str(blender_publish.app_root(app) / model)
            except blender_publish.PublishError:
                pass
        context.window_manager.fileselect_add(self)
        return {"RUNNING_MODAL"}

    def draw(self, context):
        self.layout.prop_search(self, "collection", bpy.data, "collections")

    def execute(self, context):
        try:
            app_root, target = blender_publish.split_model_path(bpy.path.abspath(self.filepath))
            link(app_root, target, self.collection or None)
        except blender_publish.PublishError as error:
            self.report({"ERROR"}, str(error))
            return {"CANCELLED"}
        self.report({"INFO"}, f"Linked to {target}: save the .blend to keep the link")
        return {"FINISHED"}


class BAGI_OT_unlink(bpy.types.Operator):
    bl_idname = "bagi.unlink"
    bl_label = "Unlink"
    bl_description = "Forget the app model of this scene; the app's file stays"
    bl_options = {"UNDO"}

    def execute(self, context):
        for key in (APP_PROPERTY, MODEL_PROPERTY, COLLECTION_PROPERTY):
            context.scene.pop(key, None)
        setattr(context.scene, LIVE_PROPERTY, False)
        _results.pop(_result_key(context.scene), None)
        return {"FINISHED"}


class BAGI_OT_export(bpy.types.Operator):
    bl_idname = "bagi.export"
    bl_label = "Export to app"
    bl_description = "Export this scene and replace the linked model, once the engine has read the new file"

    @classmethod
    def poll(cls, context):
        return linked(context.scene) is not None

    def execute(self, context):
        result = publish()
        if not result["ok"]:
            self.report({"ERROR"}, result["error"])
            return {"CANCELLED"}
        for warning in result["warnings"]:
            self.report({"WARNING"}, warning)
        self.report({"INFO"}, f"Exported to {result['path']}")
        return {"FINISHED"}


def _wrapped(layout, sentence, icon):
    for index, line in enumerate(textwrap.wrap(sentence, PANEL_TEXT_WIDTH)):
        layout.label(text=line, icon="BLANK1" if index else icon)


class BAGI_PT_live(bpy.types.Panel):
    bl_idname = "BAGI_PT_live"
    bl_label = "Live link"
    bl_space_type = "VIEW_3D"
    bl_region_type = "UI"
    bl_category = "Bagi"

    def draw(self, context):
        layout = self.layout
        scene = context.scene
        current = linked(scene)
        if current is None:
            layout.operator(BAGI_OT_link.bl_idname)
            return
        app, model, collection = current
        layout.label(text=f"{app}: {model}")
        layout.label(text=f"Collection: {collection}" if collection else "Exports what is visible")
        layout.prop(scene, LIVE_PROPERTY)
        layout.operator(BAGI_OT_export.bl_idname, icon="EXPORT")
        row = layout.row()
        row.operator(BAGI_OT_link.bl_idname, text="Change link")
        row.operator(BAGI_OT_unlink.bl_idname)
        result = _results.get(_result_key(scene))
        if result is None:
            return
        box = layout.box()
        if not result["ok"]:
            _wrapped(box, result["error"], "ERROR")
            return
        box.label(text="Exported", icon="CHECKMARK")
        for warning in result["warnings"]:
            _wrapped(box, warning, "INFO")


def _popup(sentence):
    def draw(menu, context):
        for line in textwrap.wrap(sentence, POPUP_TEXT_WIDTH):
            menu.layout.label(text=line)

    bpy.context.window_manager.popup_menu(draw, title="Bagi: not exported to the app", icon="ERROR")


@persistent
def _on_save(path="", *_):
    """Export on save, of the scene on screen. It runs after the .blend is written, and nothing leaves it: a save is never
    stopped."""
    try:
        scene = bpy.context.scene
        if not getattr(scene, LIVE_PROPERTY, False) or linked(scene) is None:
            return
        # A copy saved elsewhere leaves this file as unsaved as it was
        result = publish(saved=path == bpy.data.filepath)
        # A popup without a window takes Blender down
        if not result["ok"] and not bpy.app.background and bpy.context.window:
            _popup(result["error"])
    except Exception as error:
        print(f"Bagi: export on save failed: {type(error).__name__}: {error}")


CLASSES = (BAGI_OT_link, BAGI_OT_unlink, BAGI_OT_export, BAGI_PT_live)


def register():
    for cls in CLASSES:
        bpy.utils.register_class(cls)
    description = "Export to the linked app model at every save of this .blend"
    setattr(bpy.types.Scene, LIVE_PROPERTY, bpy.props.BoolProperty(name="Export on save", description=description, default=False))
    bpy.app.handlers.save_post.append(_on_save)


def unregister():
    bpy.app.handlers.save_post.remove(_on_save)
    delattr(bpy.types.Scene, LIVE_PROPERTY)
    for cls in reversed(CLASSES):
        bpy.utils.unregister_class(cls)


def _startup_file(create):
    return Path(bpy.utils.user_resource("SCRIPTS", path="startup", create=create)) / STARTUP_FILE


def install():
    """Writes the startup script of the person's Blender and returns its path."""
    path = _startup_file(create=True)
    path.write_text(STARTUP_STUB.format(script=repr(str(Path(__file__).resolve()))), encoding="utf-8")
    return path


def main(argv):
    if "--install" in argv:
        print(f"Bagi: installed {install()}, which loads {Path(__file__).resolve()}. Restart Blender")
    elif "--uninstall" in argv:
        path = _startup_file(create=False)
        if path.is_file():
            path.unlink()
            print(f"Bagi: removed {path}. Restart Blender")
        else:
            print(f"Bagi: nothing to remove, there is no {path}")
    else:
        print("Bagi: pass --install or --uninstall after --")


if __name__ == "__main__" and "--" in sys.argv:
    main(sys.argv[sys.argv.index("--") + 1 :])
