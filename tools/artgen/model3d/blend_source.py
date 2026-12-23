"""
The record of the `.blend` a published model came from, `<stem>.blendsource.json` beside the `.glb`
(tools/artgen/model3d/CLAUDE.md, "Live link"). No `bpy`: blender_live.py writes it. Standard library only.
"""

import json
import os
import unicodedata
from pathlib import Path

import artgen_setup
import blender_publish

# The key of tools/artgen/local.json: the folder the .blend files are synced into on this machine
ROOT_SETTING = "blendRoot"
RECORD_SUFFIX = ".blendsource.json"
RECORD_FORMAT = 1
BLEND_SUFFIX = ".blend"
ROOT_COMMAND = "python3 tools/artgen/artgen.py source --root <folder>"


def record_path(model):
    model = Path(model)
    return model.with_name(model.stem + RECORD_SUFFIX)


def source_root():
    """`blendRoot` of local.json, None when this machine has none. Raises blender_publish.PublishError for a local.json that
    cannot be read."""
    folder = blender_publish.local_settings().get(ROOT_SETTING)
    return Path(folder) if isinstance(folder, str) and folder else None


def set_source_root(folder):
    """Writes `folder` into local.json as `blendRoot` and returns it. A link in it is kept: it is how the person names the
    folder. Raises blender_publish.PublishError."""
    folder = Path(os.path.abspath(folder))
    if not folder.is_dir():
        raise blender_publish.PublishError(f"{folder} is not a folder")
    settings = blender_publish.local_settings()
    settings[ROOT_SETTING] = str(folder)
    blender_publish.save_local_settings(settings)
    return folder


def safe_path(relative):
    """Whether `relative` may stand in a record: a `.blend` below the root on every system, so that nothing outside the root is
    ever opened by it."""
    if not isinstance(relative, str) or not relative.lower().endswith(BLEND_SUFFIX) or "\0" in relative:
        return False
    return not any(part in ("", ".", "..") or "\\" in part or ":" in part for part in relative.split("/"))


def relative_source(blend, root):
    """The path of `blend` under `root` with `/` and in NFC, None when it is not under it. As written first and then with the
    links resolved: a synced folder is often reached through one."""
    for spelling in (os.path.abspath, os.path.realpath):
        file, folder = Path(spelling(blend)), Path(spelling(root))
        if file.is_relative_to(folder):
            return unicodedata.normalize("NFC", file.relative_to(folder).as_posix())
    return None


def _identity(path):
    return {"sha256": artgen_setup.sha256_of(path), "bytes": os.path.getsize(path)}


def _source_of(blend):
    """The relative path of `blend` for a record; raises blender_publish.PublishError with the reason there is none."""
    if not blend:
        raise blender_publish.PublishError("the .blend was never saved")
    root = source_root()
    if root is None:
        raise blender_publish.PublishError(f"set the folder of your .blend files once with `{ROOT_COMMAND}`")
    if not root.is_dir():
        raise blender_publish.PublishError(f"the folder of your .blend files, {root}, is not there")
    relative = relative_source(blend, root)
    if relative is None:
        raise blender_publish.PublishError(f"the .blend is not under the folder of your .blend files, {root}")
    if not safe_path(relative):
        raise blender_publish.PublishError(f"'{relative}' cannot be written as a path that is safe on every system")
    return relative


def _write(path, data):
    part = path.with_name(f".{path.name}.{os.getpid()}.part")
    try:
        part.write_bytes((json.dumps(data, indent=2, ensure_ascii=False) + "\n").encode("utf-8"))
        os.replace(part, path)
    finally:
        part.unlink(missing_ok=True)


def record(model, blend, export, unsaved):
    """Writes the record beside `model`: the `.blend` at `blend` ("" for one never saved) as it is on disk, the model's own hash,
    `export` as given. Returns the warnings and raises nothing; without a record an earlier one stays, and its model hash shows
    that it is old."""
    try:
        source = {"path": _source_of(blend), **_identity(blend)}
        data = {"format": RECORD_FORMAT, "source": source, "model": _identity(model), "export": export, "unsaved": bool(unsaved)}
        _write(record_path(model), data)
    except Exception as error:  # the model is published already: no failure of the record may undo that answer
        return [f"no record of the model's source: {error}"]
    return ["the .blend has unsaved changes: the record of the model's source holds the hash of the saved file"] if unsaved else []
