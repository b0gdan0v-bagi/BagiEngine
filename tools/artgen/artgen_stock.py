"""
A model somebody else made (`artgen.py stock`, tools/artgen/model3d/CLAUDE.md): the `.glb` is staged in the game with a provenance
that says who made it and on what terms, and goes into the game through the editor's Accept, as a generated pick does. Standard
library only.
"""

import json
import re
import shutil
from datetime import datetime, timezone
from pathlib import Path

import artgen_model
import artgen_picks
import artgen_preset
import artgen_service
from artgen_picks import PicksRefused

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


def pick_of(path, attribution, verdict=None, now=None):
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
    provenance_path = path.with_name(path.stem + artgen_service.PROVENANCE_SUFFIX)
    return artgen_picks.Pick(path, provenance_path, record, record["kind"], record["subject"], record["seed"], record["preset"], draft)


def check_name(game_root, path, name, attribution, replace):
    """A PicksRefused for a name the editor does not take, or one the game has and `replace` does not give up."""
    artgen_picks.check_names([name], [pick_of(path, attribution)], artgen_picks.taken_names(game_root), replace)


def stage(game_root, path, name, attribution, verdict=None):
    """Copies the file into the game as `artgen/out/stock/<name>.glb` with its provenance, and returns that pick."""
    folder = Path(game_root) / STAGE_FOLDER
    folder.mkdir(parents=True, exist_ok=True)
    staged = folder / f"{name}{artgen_model.MODEL_SUFFIX}"
    if staged.resolve() != path.resolve():
        shutil.copyfile(path, staged)
    pick = pick_of(staged, attribution, verdict)
    pick.provenance_path.write_text(json.dumps(pick.provenance, indent=2) + "\n", encoding="utf-8")
    return pick


def describe(path, name, attribution, verdict):
    if verdict is None:
        counts = "not checked: no --exe"
    elif verdict["passed"] is None:
        counts = f"not checked: {verdict['error']}"
    else:
        counts = f"{verdict['metrics'].get('triangles', '?')} triangles"
    row = f"no row in {NOTICES_FILE}" if attribution["licence"] == LICENCE_NO_ROW else f"a row in {NOTICES_FILE}"
    return (f"{name}: {path.name} -> {artgen_picks.ASSETS_FOLDER}/{name}{artgen_model.MODEL_SUFFIX} ({counts}), "
            f"\"{attribution['title']}\" by {attribution['author']}, {attribution['licence']}: {row}")
