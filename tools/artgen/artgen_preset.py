"""
Style presets (tools/artgen/CLAUDE.md, "Presets"): load and check them.

A preset is a JSON file of the app, `<app root>/artgen/presets/<name>.json`, or one of the engine's starters in `tools/artgen/presets/`
(the app's of the same name wins), or a draft the editor sends inline: all three go through `parse_preset`. It names a provider
(artgen_providers.py), which checks its own part of the preset; the rest is the same for every provider and checked here.
"""

import hashlib
import json
import math
import re
from dataclasses import dataclass, field
from pathlib import Path

import artgen_checks
import artgen_reference

ENGINE_PRESETS = Path(__file__).resolve().parent / "presets"
PRESET_FORMAT = 1
SUBJECT_TOKEN = "{subject}"
PROVIDER_KEY = "provider"
# Of a provider with workflows; one without refuses the key
WORKFLOW_KEY = "workflow"
# The provider of a preset that names none
DEFAULT_PROVIDER = "comfyui"
# The reference picture of a run (artgen_reference.py); also the key of a workflow's map of modes
REFERENCE_KEY = "reference"
# What a preset makes; also a key of a workflow's inputs file
KIND_KEY = "kind"
KIND_IMAGE = "image"
KIND_AUDIO = "audio"
KIND_MODEL = "model"
KINDS = (KIND_IMAGE, KIND_AUDIO, KIND_MODEL)
# A preset's key: false, or the thresholds of artgen_checks.DEFAULTS to change
CHECKS_KEY = "checks"
# A preset's key: how many extra images the service may make when too few pass their checks (artgen_service.py), at most MAX_EXTRA
REGENERATE_KEY = "regenerate"
REGENERATE_NAMES = ("extra", "minPass")
MAX_EXTRA = 16
# What only a picture has so far: a model preset refuses each
MODEL_REFUSED_KEYS = ("size", CHECKS_KEY, "regenerate", REFERENCE_KEY, "accept", "atlas")
# A model preset's key: the cleanup in Blender (model3d/CLAUDE.md), an object of CLEANUP_NAMES; absent is no cleanup
CLEANUP_KEY = "cleanup"
CLEANUP_NAMES = ("triangles", "collisionParts", "lods")
MAX_CLEANUP_TRIANGLES = 1_000_000
# The levels of detail of a cleanup (artgen_model.py); kMaxModelLodLevels of BECore/Model/GltfLodWriter.h
LODS_NAMES = ("levels", "ratios", "screenSizes")
MAX_LOD_LEVELS = 6
# The most collision parts a preset or a command may ask a cleanup for (MAX_PARTS of model3d/collision/)
MAX_COLLISION_PARTS = 32
# The length of a sound in seconds, a param of a sound preset
DURATION_INPUT = "duration"
# What a preset is called on disk and in a request: a safe file name on every platform
PRESET_NAME = re.compile(r"^[A-Za-z0-9_-]{1,64}$")
DRAFT = "draft"
SOURCE_APP = "app"
SOURCE_ENGINE = "engine"


class PresetError(Exception):
    """A preset or workflow that cannot be used; the message names the file (or the draft)."""


@dataclass
class Preset:
    name: str
    path: Path | None  # None for a draft
    title: str
    prompt: str
    provider: str = DEFAULT_PROVIDER
    settings: object = None  # the provider's part of the preset, as its spec made it
    workflow: object = None  # the artgen_comfyui.Workflow of a provider with workflows, else None
    negative: str = ""
    width: int | None = None
    height: int | None = None
    params: dict = field(default_factory=dict)
    file_hash: str = ""
    source: str = SOURCE_APP  # app, engine or draft
    data: dict = field(default_factory=dict)  # the preset as written, for the form and the provenance
    kind: str = KIND_IMAGE  # what the preset makes
    reference: dict | None = None  # the checked `reference` of the file (artgen_reference.parse_reference), None when it has none
    checks: dict | None = None  # the thresholds of the cut-out checks (defaults merged with the file's), None when off or for no image
    regenerate: dict | None = None  # {"minPass": int | None, "extra": int} of the file, None when it has none
    cleanup: dict | None = None  # the `cleanup` of a model preset ({} is the settings file's defaults), None when it has none

    @property
    def duration(self):
        """The seconds of a sound: the preset's `duration`, else the workflow's own; None for an image or when neither says."""
        if self.kind != KIND_AUDIO:
            return None
        if DURATION_INPUT in self.params:
            return self.params[DURATION_INPUT]
        return self.workflow.default_of(DURATION_INPUT) if self.workflow else None


def read_json(path):
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError) as error:
        raise PresetError(f"{path}: {error}") from error


def folders(app_root, kind, engine_folder):
    """Where files of a kind are looked up, as (folder, source): the app's before the engine's."""
    return ([(Path(app_root) / "artgen" / kind, SOURCE_APP)] if app_root else []) + [(engine_folder, SOURCE_ENGINE)]


def content_hash(data):
    """The hash of a preset's content, the same for a draft and for a file that holds the same JSON."""
    return hashlib.sha256(json.dumps(data, sort_keys=True, separators=(",", ":")).encode("utf-8")).hexdigest()


def _parse_regenerate(value, label):
    where = f"{label}: \"{REGENERATE_KEY}\""
    if not isinstance(value, dict):
        raise PresetError(f"{where} must be an object with \"extra\" and optionally \"minPass\"")
    for name in value:
        if name not in REGENERATE_NAMES:
            raise PresetError(f"{where} has no key '{name}' (it has: {', '.join(REGENERATE_NAMES)})")
    extra = value.get("extra")
    if type(extra) is not int or not 1 <= extra <= MAX_EXTRA:
        raise PresetError(f"{where}: \"extra\" is required and must be an integer from 1 to {MAX_EXTRA}")
    min_pass = value.get("minPass")
    if "minPass" in value and (type(min_pass) is not int or min_pass < 1):
        raise PresetError(f"{where}: \"minPass\" must be an integer 1 or more")
    return {"minPass": min_pass, "extra": extra}


def _is_number(value):
    return type(value) in (int, float) and math.isfinite(value)


def _parse_lods(value, cleanup_where):
    """The engine's own rules (MakeModelLods), held here so that a preset it would refuse is refused before the generator is paid."""
    where = f"{cleanup_where}: \"lods\""
    if not isinstance(value, dict):
        raise PresetError(f"{where} must be an object (empty for the engine's levels of detail)")
    for name in value:
        if name not in LODS_NAMES:
            raise PresetError(f"{where} has no key '{name}' (it has: {', '.join(LODS_NAMES)})")
    counts = []
    if "levels" in value:
        levels = value["levels"]
        if type(levels) is not int or not 1 <= levels <= MAX_LOD_LEVELS:
            raise PresetError(f"{where}: \"levels\" must be an integer from 1 to {MAX_LOD_LEVELS}")
        counts.append(levels)
    if "ratios" in value:
        ratios = value["ratios"]
        if (not isinstance(ratios, list) or not 1 <= len(ratios) < MAX_LOD_LEVELS or not all(map(_is_number, ratios))
                or not all(0 < ratio < before for before, ratio in zip([1, *ratios], ratios))):
            raise PresetError(f"{where}: \"ratios\" must be 1 to {MAX_LOD_LEVELS - 1} numbers above 0 and below 1, each below the one before")
        counts.append(len(ratios) + 1)
    if "screenSizes" in value:
        sizes = value["screenSizes"]
        if (not isinstance(sizes, list) or not 1 <= len(sizes) <= MAX_LOD_LEVELS or not all(map(_is_number, sizes))
                or not all(0 <= size <= before for before, size in zip([*sizes[:1], *sizes], sizes))):
            raise PresetError(f"{where}: \"screenSizes\" must be 1 to {MAX_LOD_LEVELS} numbers from 0, none above the one before")
        counts.append(len(sizes))
    if len(set(counts)) > 1:
        raise PresetError(f"{where}: \"levels\", \"ratios\" (one per level after level 0) and \"screenSizes\" (one per level) disagree on the count")


def _parse_cleanup(value, label):
    where = f"{label}: \"{CLEANUP_KEY}\""
    if not isinstance(value, dict):
        raise PresetError(f"{where} must be an object (empty for the defaults of model3d/export_settings.json)")
    for name in value:
        if name not in CLEANUP_NAMES:
            raise PresetError(f"{where} has no key '{name}' (it has: {', '.join(CLEANUP_NAMES)})")
    triangles = value.get("triangles")
    if "triangles" in value and (type(triangles) is not int or not 1 <= triangles <= MAX_CLEANUP_TRIANGLES):
        raise PresetError(f"{where}: \"triangles\" must be an integer from 1 to {MAX_CLEANUP_TRIANGLES}")
    parts = value.get("collisionParts")
    if "collisionParts" in value and (type(parts) is not int or not 0 <= parts <= MAX_COLLISION_PARTS):
        raise PresetError(f"{where}: \"collisionParts\" must be an integer from 0 to {MAX_COLLISION_PARTS}")
    if "lods" in value:
        _parse_lods(value["lods"], where)
    return dict(value)


def parse_preset(data, name, app_root=None, label=None, path=None, source=SOURCE_APP, file_hash=None):
    """Checks a preset's content (from a file or a draft of the editor) and makes the Preset. `label` names it in every error."""
    import artgen_providers  # a provider's module builds on this one

    label = label or str(path or name)
    if not isinstance(data, dict):
        raise PresetError(f"{label}: a preset is a JSON object")
    if data.get("preset") != PRESET_FORMAT:
        raise PresetError(f"{label}: \"preset\" must be {PRESET_FORMAT} (the format version)")
    if not isinstance(data.get("prompt"), str) or not data["prompt"]:
        raise PresetError(f"{label}: \"prompt\" is required")
    for key in ("title", "negative", PROVIDER_KEY):
        if key in data and not isinstance(data[key], str):
            raise PresetError(f"{label}: \"{key}\" must be text")
    size = data.get("size")
    if size is not None and not (isinstance(size, list) and len(size) == 2 and all(type(v) is int and v > 0 for v in size)):
        raise PresetError(f"{label}: \"size\" must be [width, height]")
    params = data.get("params", {})
    if not isinstance(params, dict):
        raise PresetError(f"{label}: \"params\" must be an object")
    spec = artgen_providers.spec_of(data.get(PROVIDER_KEY, DEFAULT_PROVIDER), label)
    kind, settings = spec.check_preset(data, label, app_root)
    if kind == KIND_MODEL:
        for key in MODEL_REFUSED_KEYS:
            # The one reference a model takes is the picture it is made from, which an order can carry only inside a preset
            if key in data and not (key == REFERENCE_KEY and artgen_reference.is_of_model(data[key])):
                raise PresetError(f"{label}: a model has no \"{key}\"")
    cleanup = None
    if CLEANUP_KEY in data:
        if kind != KIND_MODEL:
            raise PresetError(f"{label}: only a model has a \"{CLEANUP_KEY}\"")
        cleanup = _parse_cleanup(data[CLEANUP_KEY], label)
    reference = None
    if REFERENCE_KEY in data:
        if kind == KIND_AUDIO:
            raise PresetError(f"{label}: a sound has no \"{REFERENCE_KEY}\"")
        reference = artgen_reference.parse_reference(data[REFERENCE_KEY], label, spec)
        spec.check_preset_reference(reference["mode"], settings, label)
    checks = None
    if kind == KIND_IMAGE and data.get(CHECKS_KEY) is not False:
        try:
            checks = artgen_checks.merge_thresholds(data.get(CHECKS_KEY, {}))
        except ValueError as error:
            raise PresetError(f"{label}: \"{CHECKS_KEY}\" {error}") from error
    elif kind == KIND_AUDIO and CHECKS_KEY in data:
        raise PresetError(f"{label}: a sound has no \"{CHECKS_KEY}\"")
    regenerate = None
    if REGENERATE_KEY in data:
        if kind != KIND_IMAGE:
            raise PresetError(f"{label}: a sound has no \"{REGENERATE_KEY}\" (it has no checks that could fail)")
        if checks is None:
            raise PresetError(f"{label}: \"{REGENERATE_KEY}\" needs the checks, and \"{CHECKS_KEY}\" is false")
        regenerate = _parse_regenerate(data[REGENERATE_KEY], label)
    return Preset(
        name=name,
        path=path,
        title=data.get("title", name),
        prompt=data["prompt"],
        provider=spec.name,
        settings=settings,
        workflow=settings if spec.has_workflows else None,
        negative=data.get("negative", ""),
        width=size[0] if size else None,
        height=size[1] if size else None,
        params=dict(params),
        file_hash=file_hash or content_hash(data),
        source=source,
        data=data,
        kind=kind,
        reference=reference,
        checks=checks,
        regenerate=regenerate,
        cleanup=cleanup,
    )


def load_preset(path, app_root=None, source=SOURCE_APP):
    path = Path(path)
    data = read_json(path)
    return parse_preset(data, path.stem, app_root, path=path, source=source, file_hash=hashlib.sha256(path.read_bytes()).hexdigest())


def preset_path(name, app_root=None):
    """The file of a preset by name, the app's before the engine's, with its source; None when neither has it."""
    if not PRESET_NAME.match(name or ""):
        return None
    for folder, source in folders(app_root, "presets", ENGINE_PRESETS):
        path = folder / f"{name}.json"
        if path.is_file():
            return path, source
    return None


def find_preset(name, app_root=None):
    found = preset_path(name, app_root)
    if found is None:
        raise PresetError(f"no preset '{name}' in the app's artgen/presets/ or the engine's")
    return load_preset(found[0], app_root, source=found[1])


def find_presets(app_root=None):
    """Every preset the app can use, by name: the app's, then the engine's starters it does not override. A broken one is its
    PresetError (with `.source` and, when the file is JSON, `.data`), not skipped silently."""
    found = {}
    for folder, source in folders(app_root, "presets", ENGINE_PRESETS):
        for path in sorted(folder.glob("*.json")) if folder.is_dir() else []:
            if path.stem in found or not PRESET_NAME.match(path.stem):
                continue
            try:
                found[path.stem] = load_preset(path, app_root, source=source)
            except PresetError as error:
                error.source = source
                try:
                    error.data = json.loads(path.read_text(encoding="utf-8"))
                except (OSError, ValueError):
                    error.data = None
                found[path.stem] = error
    return found


def final_prompt(preset, subject):
    if SUBJECT_TOKEN in preset.prompt:
        return preset.prompt.replace(SUBJECT_TOKEN, subject)
    return f"{subject}, {preset.prompt}" if subject else preset.prompt
