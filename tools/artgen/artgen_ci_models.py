"""
What a CI run hands on of the models in a folder of the store (tools/artgen/ci/CLAUDE.md, "Model runs"): their pictures, one
Blender scene of them all and the models themselves, each in a folder of its own, since the CI takes pictures, shown on its page,
from a folder that holds nothing else. Standard library only.
"""

import json
import os
import shutil
import sys
from pathlib import Path

ARTGEN_DIR = Path(__file__).resolve().parent
sys.path.insert(0, str(ARTGEN_DIR))
sys.path.insert(0, str(ARTGEN_DIR / "model3d"))

import artgen_ci  # noqa: E402
import artgen_service  # noqa: E402
import artgen_store  # noqa: E402
import model_scene  # noqa: E402
import model_views  # noqa: E402

SCENE_FILE = "models.blend"
# Stands in an artifact folder that has nothing to hand on, and says why: the CI fails a job whose declared artifact is missing
NONE_FILE = "none.txt"


def _beside(pictures, suffix):
    path = Path(os.path.abspath(pictures))
    return path.parent / (path.name + suffix)


def scene_folder(pictures):
    """The folder of the scene of a run whose pictures go to `pictures`."""
    return _beside(pictures, artgen_ci.SCENE_SUFFIX)


def models_folder(pictures):
    """The folder of the models of a run whose pictures go to `pictures`."""
    return _beside(pictures, artgen_ci.MODELS_SUFFIX)


def write_none(folder, reason):
    folder.mkdir(parents=True, exist_ok=True)
    (folder / NONE_FILE).write_text(reason + "\n", encoding="utf-8")


def provenance_of(model):
    """Where the provenance of a model (or of its picture) is, whether there is one or not."""
    return model.with_name(model.stem + artgen_service.PROVENANCE_SUFFIX)


def copy_models(selection, folder):
    """The models of `model_views.select_models` and their provenance into `folder`, each under its path in the selection. A record
    of an app's accepted model (`artgen_service.record_beside`) goes out under the name the pipeline reads."""
    for model, relative in selection:
        target = folder / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(model, target)
        sidecar = artgen_service.record_beside(model)
        if sidecar.is_file():
            shutil.copyfile(sidecar, provenance_of(target))


def _record_path(picture, pictures, run_folder):
    """Adds `modelFile.path` to the sidecar of a picture: where an Accept finds the model of it on this machine."""
    sidecar = provenance_of(picture)
    record = json.loads(sidecar.read_text(encoding="utf-8"))
    model = run_folder / picture.parent.relative_to(pictures) / record["modelFile"]["file"]
    record["modelFile"]["path"] = artgen_store.path_in_store(model, run_folder)
    sidecar.write_text(json.dumps(record, indent=2) + "\n", encoding="utf-8")


def _make_scene(run_folder, folder, blender, tell):
    """The scene is for looking only, so a run whose scene cannot be made still hands on the rest."""
    answer = model_scene.build_scene(run_folder, folder / SCENE_FILE, blender=blender, tell=tell)
    if not answer["ok"]:
        reason = f"the scene could not be made: {answer['error']}"
        print(f"warning: {reason}", file=sys.stderr, flush=True)
        write_none(folder, reason)


def hand_on(run_folder, pictures, blender, tell_picture, tell_scene):
    """The pictures of the models of the store's `run_folder` into `pictures`, the scene and the models into the folders beside it
    (`scene_folder`, `models_folder`); all three must be empty or new. The two `tell`s get the progress lines of the pictures and of
    the scene, which the caller prints as its page is to read them. Answers {"made": [picture paths], "failed": [{"model", "error"}]
    for the models without a picture, "error": why nothing is handed on, else None}: a run with no picture at all has nothing to
    pick from."""
    run_folder, pictures = Path(run_folder), Path(pictures)
    views = model_views.make_views(run_folder, pictures, blender, tell_picture)
    made, failed = views["made"], views["failed"]
    if not made:
        error = views["error"] or f"no model has a picture, the first one: {failed[0]['model']}: {failed[0]['error']}"
        return {"made": made, "failed": failed, "error": error}
    try:
        for picture in made:
            _record_path(Path(picture), pictures, run_folder)
        _make_scene(run_folder, scene_folder(pictures), blender, tell_scene)
        copy_models(model_views.select_models(run_folder), models_folder(pictures))
    except OSError as error:
        return {"made": made, "failed": failed, "error": f"the models cannot be handed on: {error}"}
    return {"made": made, "failed": failed, "error": None}
