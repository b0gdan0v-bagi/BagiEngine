"""
Publishes an exported `.glb` into an app's assets (tools/artgen/model3d/CLAUDE.md, "Live link"): where a linked model lies on this
machine, and the replacement of the app's file once the engine has read the new one. No `bpy`: blender_live.py exports. Standard
library only.
"""

import json
import os
import shutil
from pathlib import Path

import artgen_model
import comfyui_check

# The key of tools/artgen/local.json: the folder of each linked game on this machine, by the folder's name
APP_ROOTS_SETTING = "gameRoots"
ASSETS_DIR = "assets"


class PublishError(Exception):
    """Why a link or a publish cannot go on, in one sentence."""


def failed(sentence):
    return {"ok": False, "error": sentence}


def local_settings():
    """local.json as an object; a file that cannot be understood is refused, so that nothing overwrites it."""
    path = Path(comfyui_check.LOCAL_SETTINGS)
    try:
        settings = json.loads(path.read_text(encoding="utf-8"))
    except FileNotFoundError:
        return {}
    except (OSError, ValueError) as error:
        raise PublishError(f"{path} cannot be read: {error}") from error
    if not isinstance(settings, dict) or not isinstance(settings.get(APP_ROOTS_SETTING, {}), dict):
        raise PublishError(f"{path} must be an object, and its {APP_ROOTS_SETTING} an object too")
    return settings


def save_local_settings(settings):
    """Replaces local.json with `settings` in one step."""
    path = Path(comfyui_check.LOCAL_SETTINGS)
    part = path.with_name(f"{path.name}.{os.getpid()}.part")
    try:
        part.write_text(json.dumps(settings, indent=2) + "\n", encoding="utf-8")
        os.replace(part, path)
    except OSError as error:
        raise PublishError(f"{path} cannot be written: {error}") from error


def app_root(name):
    folder = local_settings().get(APP_ROOTS_SETTING, {}).get(name)
    if not isinstance(folder, str) or not folder:
        raise PublishError(f"this machine has no folder for the app '{name}': link the model again")
    return Path(folder)


def remember_app_root(folder):
    """Writes the folder into local.json under its name, keeping every other key, and returns the name."""
    folder = Path(folder).resolve()
    settings = local_settings()
    settings[APP_ROOTS_SETTING] = settings.get(APP_ROOTS_SETTING, {}) | {folder.name: str(folder)}
    save_local_settings(settings)
    return folder.name


def check_target(target):
    """A linked model is a virtual path `assets/.../<name>.glb`: nothing absolute, no `..` and no separator of another system."""
    parts = str(target).split("/")
    if len(parts) < 2 or parts[0] != ASSETS_DIR or any(part in ("", ".", "..") or "\\" in part or ":" in part for part in parts):
        raise PublishError(f"'{target}' is not a path under {ASSETS_DIR}/ of an app")
    if not parts[-1].endswith(artgen_model.MODEL_SUFFIX) or parts[-1] == artgen_model.MODEL_SUFFIX:
        raise PublishError(f"'{target}' does not name a {artgen_model.MODEL_SUFFIX} file")
    return "/".join(parts)


def resolve_target(folder, target):
    """The real file of `target` in the app at `folder`. A link may not lead it out of the app or to another kind of file."""
    root = Path(folder).resolve()
    if not (root / ASSETS_DIR).is_dir():
        raise PublishError(f"{root} is not the folder of an app: it has no {ASSETS_DIR}/")
    path = (root / check_target(target)).resolve()
    if not path.is_relative_to(root) or path.suffix != artgen_model.MODEL_SUFFIX:
        raise PublishError(f"'{target}' is a link out of the app or to another kind of file")
    return path


def split_model_path(file):
    """(app folder, virtual path) of a file chosen by its path: the app is what holds the nearest `assets` above it."""
    path = Path(os.path.abspath(file))
    for folder in path.parents:
        if folder.name == ASSETS_DIR:
            return folder.parent, check_target(f"{ASSETS_DIR}/{path.relative_to(folder).as_posix()}")
    raise PublishError(f"{path} is not under the {ASSETS_DIR}/ folder of an app")


def _engine_program(folder):
    """`engineProgram` of local.json. A relative one is taken from the app first: Blender's working folder says nothing."""
    program = artgen_model.engine_program()
    if program and not os.path.isabs(program) and (Path(folder) / program).is_file():
        return str(Path(folder) / program)
    return program


def _replace(source, destination):
    # The name does not end in .glb, so that nothing takes a half copy for a model
    part = destination.with_name(f".{destination.name}.{os.getpid()}.part")
    destination.parent.mkdir(parents=True, exist_ok=True)
    try:
        shutil.copyfile(source, part)
        os.replace(part, destination)
    finally:
        part.unlink(missing_ok=True)


def publish(exported, folder, target, triangles_required=True):
    """Replaces the app's file with `exported` when the engine reads it: {"ok": True, "path", "metrics", "warnings"}, else
    {"ok": False, "error": "<one sentence>"} with the app's file as it was. Without a verdict nothing is published. `triangles_required`
    is false for a file that is not there to be drawn, such as a layout."""
    try:
        destination = resolve_target(folder, target)
        program = _engine_program(folder)
        if not program:
            raise PublishError(f'no engine program judges the file: set "{artgen_model.ENGINE_SETTING}" in {comfyui_check.LOCAL_SETTINGS}')
        verdict = artgen_model.check_model(program, exported)
        if verdict["passed"] is False:
            raise PublishError(f"the engine refuses the file: {verdict['error']}")
        if verdict["passed"] is not True:
            raise PublishError(verdict["error"])
        # An export of nothing (every object hidden, an empty collection) is a file the engine reads
        if triangles_required and verdict["metrics"].get("triangles") == 0:
            raise PublishError("the export holds no triangle")
        _replace(exported, destination)
    except PublishError as error:
        return failed(str(error))
    except OSError as error:
        return failed(f"'{target}' cannot be written: {error}")
    metrics = verdict["metrics"]
    return {"ok": True, "path": str(destination), "metrics": metrics, "warnings": list(metrics.get("warnings", []))}
