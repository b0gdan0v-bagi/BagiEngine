#!/usr/bin/env python3
"""
The step of an app's `artgen-folder` CI pipeline: the models of a folder of the machine's inbox, handed on as a run of a model preset
hands on its own (tools/artgen/ci/CLAUDE.md, "A folder of the inbox"). Standard library only.

    ARTGEN_FOLDER=<name> python3 tools/artgen/ci_folder.py --app-root .

The name is free text from a page, so it comes from the environment only. Every `.glb` of that folder (never `*.raw.glb`) is copied
with its provenance, subfolders kept, into a new folder of the model store (artgen_store.py), and from there the pictures go to
`<app root>/artgen/out/ci` and the scene and the models into the two folders named after it, all three empty or new. The inbox is
only read. The pictures' `[k/n]` lines are the job's progress.

Exit codes: 0 done (a model without a picture is data, named at the end), 1 the models cannot be copied or handed on, or none has a
picture, 2 a refusal before anything is written (a bad name, no such folder, no model or more than the CI takes, a file that leads
out of the folder, a name the CI would not list, no Blender, a non-empty output folder), 130 cancelled.
"""

import argparse
import os
import re
import sys
from pathlib import Path

ARTGEN_DIR = Path(__file__).resolve().parent
sys.path.insert(0, str(ARTGEN_DIR))
sys.path.insert(0, str(ARTGEN_DIR / "model3d"))

import artgen_blender  # noqa: E402
import artgen_ci  # noqa: E402
import artgen_ci_models  # noqa: E402
import artgen_service  # noqa: E402
import artgen_store  # noqa: E402
import ci_generate  # noqa: E402
import model_views  # noqa: E402

# The CI's rule for the name of a picture and of its folders (BagiEngineSite docs/ci.md): a job with any other name fails at its end
LISTED_NAME = re.compile(r"[A-Za-z0-9][A-Za-z0-9 ._+()-]{0,199}")


def check_listed(selection):
    for _, relative in selection:
        for part in (*relative.parts[:-1], relative.stem + model_views.PICTURE_SUFFIX):
            if not LISTED_NAME.fullmatch(part):
                raise ci_generate.Refusal(f"{relative.as_posix()!r}: the CI would not list '{part}': a name is Latin letters, digits, "
                                          "spaces and ._+()-, and begins with a letter or a digit")


def select(name, environ):
    """The models of the inbox folder `name` as `model_views.select_models` answers; refused unless every file a copy would read
    is really in that folder."""
    if not name:
        raise ci_generate.Refusal(f"{artgen_ci.FOLDER_ENV} is not set or is empty: the name of a folder of the inbox is needed")
    folder = artgen_store.inbox_folder(name, environ)
    selection = model_views.select_models(folder)
    if len(selection) > artgen_ci.MAX_PICTURES:
        raise ci_generate.Refusal(f"{len(selection)} models are more than the {artgen_ci.MAX_PICTURES} a run may hold")
    check_listed(selection)
    for model, _ in selection:
        for file in (model, artgen_service.record_beside(model)):
            if file.is_file() and not artgen_store.inside(file, folder):
                raise ci_generate.Refusal(f"{file} leads out of the folder '{name}'")
    return selection


def main(argv=None, environ=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--app-root", required=True, help="the app repository, whose artgen/out/ gets what is handed on")
    args = parser.parse_args(argv)
    environ = os.environ if environ is None else environ
    pictures = Path(args.app_root).joinpath(*artgen_ci.CI_OUT.split("/"))
    try:
        selection = select(environ.get(artgen_ci.FOLDER_ENV), environ)
        if artgen_blender.find_blender() is None:
            raise ci_generate.Refusal(f"the pictures of 3D models need Blender and none is found: install it or set "
                                      f"\"{artgen_blender.BLENDER_SETTING}\" in tools/artgen/local.json")
        for folder in (pictures, artgen_ci_models.scene_folder(pictures), artgen_ci_models.models_folder(pictures)):
            ci_generate.check_folder(folder)
    except (ci_generate.Refusal, artgen_store.InboxError, model_views.Refused, OSError) as error:
        print(f"error: {error}", file=sys.stderr)
        return ci_generate.EXIT_REFUSED
    try:
        store = artgen_store.new_run_folder(args.app_root, environ)
        print(f"copying {len(selection)} models into {store}", flush=True)
        artgen_ci_models.copy_models(selection, store)
    except KeyboardInterrupt:
        print("cancelled", file=sys.stderr)
        return ci_generate.EXIT_CANCELLED
    except OSError as error:
        print(f"error: the models cannot be copied into the store: {error}", file=sys.stderr)
        return ci_generate.EXIT_FAILED
    return ci_generate.hand_on_models(store, pictures, lambda line: print(line, flush=True))


if __name__ == "__main__":
    sys.exit(main())
