"""
A model somebody else made (`artgen.py stock`, tools/artgen/model3d/CLAUDE.md): the `.glb` is staged in the app with a provenance
that says who made it and on what terms, and goes into the app through the editor's Accept, as a generated pick does. Standard
library only.
"""

import json
import re
import shutil
from datetime import datetime, timezone
from pathlib import Path

import artgen_blender
import artgen_model
import artgen_picks
import artgen_preset
import artgen_service
from artgen_picks import PicksError, PicksRefused

NOTICES_FILE = "THIRD_PARTY_NOTICES.md"
STAGE_FOLDER = "artgen/out/stock"
# The name of the draft the editor is handed: a file of its own workflow, which nothing runs
PRESET_NAME = "stock"
# The editor holds the same list and the same refused characters (ReadArtGenAttribution)
LICENCE_NO_ROW = "CC0-1.0"
LICENCES = (LICENCE_NO_ROW, "CC-BY-3.0", "CC-BY-4.0")
FIELDS = ("title", "author", "source", "licence")
BREAKS_A_ROW = re.compile(r"[|`\r\n]")


def attribution_of(title, author, source, licence):
    """The `attribution` of a provenance; a PicksRefused for an empty field, one that would break the notices table and a licence
    that is not taken."""
    attribution = dict(zip(FIELDS, (title, author, source, licence)))
    for field, value in attribution.items():
        if not value or not value.strip():
            raise PicksRefused(f"--{field} is empty")
        if BREAKS_A_ROW.search(value):
            raise PicksRefused(f"--{field} holds a '|', a backtick or a line break, which would break the table of {NOTICES_FILE}")
    if licence not in LICENCES:
        raise PicksRefused(f"the licence '{licence}' is not taken: {', '.join(LICENCES)} are")
    return attribution


def check(path, program):
    """The engine's verdict on the file in the shape of a provenance's `checks`; None without a program to ask. A PicksRefused for
    what is no `.glb` file or one the engine refuses."""
    if not path.is_file():
        raise PicksRefused(f"there is no file at {path}")
    if path.suffix.lower() != artgen_model.MODEL_SUFFIX:
        raise PicksRefused(f"{path.name} is not a {artgen_model.MODEL_SUFFIX}: only a binary glTF is taken")
    if program is None:
        return None
    verdict = artgen_model.check_model(program, path)
    if verdict["passed"] is False:
        raise PicksRefused(f"the engine refuses {path.name}: {verdict['error']}")
    return verdict


def clean(path, folder, blender, engine=None, triangles=None, collision_parts=None, lods=None):
    """Cleans the file in Blender (artgen_blender.py) into `folder`, has `engine` make its levels of detail, and returns the new path
    and the `cleanup` record of its provenance: the script's report, `lods` and `raw`, the original's name, size and sha256, as the
    service writes them. The original is only read. A PicksError with the sentence when the cleanup fails; failing levels are only
    recorded."""
    target = Path(folder) / path.name
    answer = artgen_blender.clean_model(blender, path, target, triangles=triangles, collision_parts=collision_parts)
    if not answer["ok"]:
        raise PicksError(f"the cleanup of {path.name} failed: {answer['error']}")
    record = {**answer["report"], "raw": artgen_blender.raw_record(path.name, path.read_bytes())}
    made = artgen_model.cleanup_lods(engine, target, lods)
    if made is not None:
        record["lods"] = made
    return target, record


def pick_of(path, attribution, verdict=None, now=None, cleanup=None):
    """The file as a pick the editor's Accept takes, with the provenance it gets."""
    draft = {"preset": 1, "kind": artgen_preset.KIND_MODEL, "workflow": PRESET_NAME, "prompt": "{subject}"}
    record = {
        "preset": PRESET_NAME,
        "presetData": draft,
        "kind": artgen_preset.KIND_MODEL,
        "subject": attribution["title"],
        "seed": 0,
        "attribution": attribution,
        "date": (now or datetime.now(timezone.utc)).isoformat(timespec="seconds"),
    }
    if verdict is not None:
        record["checks"] = verdict
    if cleanup is not None:
        record["cleanup"] = cleanup
    provenance_path = path.with_name(path.stem + artgen_service.PROVENANCE_SUFFIX)
    return artgen_picks.Pick(path, provenance_path, record, record["kind"], record["subject"], record["seed"], record["preset"], draft)


def check_name(app_root, path, name, attribution, replace):
    """A PicksRefused for a name the editor does not take, or one the app has and `replace` does not give up."""
    artgen_picks.check_names([name], [pick_of(path, attribution)], artgen_picks.taken_names(app_root), replace)


def stage(app_root, path, name, attribution, verdict=None, cleanup=None):
    """Copies the file into the app as `artgen/out/stock/<name>.glb` with its provenance, and returns that pick."""
    folder = Path(app_root) / STAGE_FOLDER
    folder.mkdir(parents=True, exist_ok=True)
    staged = folder / f"{name}{artgen_model.MODEL_SUFFIX}"
    if staged.resolve() != path.resolve():
        shutil.copyfile(path, staged)
    pick = pick_of(staged, attribution, verdict, cleanup=cleanup)
    pick.provenance_path.write_text(json.dumps(pick.provenance, indent=2) + "\n", encoding="utf-8")
    return pick


def describe(path, name, attribution, verdict, cleanup=None, blender=None):
    """The line of what is about to be taken: `cleanup` is the record of a cleanup made, `blender` the program that a dry run would
    clean with."""
    if cleanup is not None:
        counts = ", ".join(["cleaned", artgen_blender.summary(cleanup), *artgen_model.lods_lines(cleanup.get("lods"))])
    elif blender is not None:
        counts = f"not checked: it is cleaned first, with {blender}"
    elif verdict is None:
        counts = "not checked: no --exe"
    elif verdict["passed"] is None:
        counts = f"not checked: {verdict['error']}"
    else:
        level0 = (verdict["metrics"].get("levels") or [verdict["metrics"]])[0]  # `triangles` alone is the sum of the levels
        counts = f"{level0.get('triangles', '?')} triangles"
    row = f"no row in {NOTICES_FILE}" if attribution["licence"] == LICENCE_NO_ROW else f"a row in {NOTICES_FILE}"
    return (f"{name}: {path.name} -> {artgen_picks.ASSETS_FOLDER.as_posix()}/{name}{artgen_model.MODEL_SUFFIX} ({counts}), "
            f"\"{attribution['title']}\" by {attribution['author']}, {attribution['licence']}: {row}")
