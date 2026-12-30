"""
The picks of a CI run on this machine (tools/artgen/ci/CLAUDE.md): `fetch()` has `bagi-ci` download them, `find()` reads what it laid
down, the name functions give each pick the name it takes into the app. Standard library only.

A marked picture of a 3D model (its provenance has `modelFile`, "Pictures of a model" in model3d/CLAUDE.md) is a pick of the model:
the `.glb` is taken from the store of this machine or from a folder the person names, and only with the sha256 the picture records.
A CI page that lists `.glb` files lets the model itself be marked too, which then is one pick with its picture.

`bagi-ci picks <run> --into <folder>` lays `<folder>/<job>/<artifact>/<path>` with the provenance `<name>.artgen.json` beside each
file; the token, Google Drive and the sha256 check are the program's own, nothing of them is here and there is no HTTP. Every name
that reaches the editor's Accept is checked here first, because the editor would replace a sprite of the same name without a word.
"""

import json
import os
import re
import shutil
import subprocess
import xml.etree.ElementTree as ElementTree
from dataclasses import dataclass
from pathlib import Path

import artgen_model
import artgen_service
import artgen_store

BAGI_CI_COMMAND = ["bagi-ci"]
EXIT_OK = 0
EXIT_SOME_MISSING = 1  # something could not be taken; the program names it and the command can be run again
IMAGE_SUFFIXES = (".png", ".jpg", ".jpeg", ".webp")
AUDIO_SUFFIXES = (".flac",)
MODEL_SUFFIXES = (artgen_model.MODEL_SUFFIX,)
KIND_IMAGE = "image"
KIND_AUDIO = "audio"
KIND_MODEL = "model"
# The editor's own rule (ArtGenAccept.cpp IsValidSpriteName, kMaxSpriteNameLength): the name is also a file stem
MAX_NAME_LENGTH = 64
NAME_PATTERN = re.compile(rf"[A-Za-z0-9_-]{{1,{MAX_NAME_LENGTH}}}")
LIBRARY_FILE = Path("config") / "TextureLibrary.xml"
ASSETS_FOLDER = Path("assets") / "artgen"
ACCEPTED_SUFFIXES = (".png", ".wav", artgen_model.MODEL_SUFFIX)
# The key of a sidecar that makes a picture stand for a model
MODEL_FILE_KEY = "modelFile"


class PicksError(Exception):
    """Something about the picks that stops the work (a message for the person)."""


class PicksRefused(PicksError):
    """What the person has to change first: no `bagi-ci` or settings, files not made by tools/artgen, a name that is not allowed."""


class PicksIncomplete(PicksError):
    """The program could not take every file; running the command again takes the rest."""


class ModelNotTaken(PicksRefused):
    """One picture of a model whose model cannot be taken; `find` names every such pick in one refusal."""


@dataclass(frozen=True)
class Pick:
    path: Path
    provenance_path: Path
    provenance: dict
    kind: str
    subject: str
    seed: int
    preset: str
    preset_data: dict
    # The marked picture of a model, None for a file that was marked itself; `path` is then the model and no file of the download
    picture: Path = None


def fetch(run, folder, command=BAGI_CI_COMMAND):
    """Has `command picks <run> --into <folder>` download the picks of the server's run `run`; its output goes through to the
    person. A PicksRefused when the program is missing or refuses (exit 2), a PicksIncomplete on exit 1."""
    if isinstance(run, bool) or not isinstance(run, int) or run < 1:
        raise PicksRefused(f"the run is a number from 1, not {run!r}")
    program = shutil.which(command[0])
    if program is None:
        raise PicksRefused(f"{command[0]} is not on PATH: it is the program that downloads the picks from the CI server")
    try:
        completed = subprocess.run([program, *command[1:], "picks", str(run), "--into", str(folder)], check=False)
    except OSError as error:
        raise PicksRefused(f"{command[0]} cannot be started: {error}") from error
    if completed.returncode == EXIT_OK:
        return
    if completed.returncode == EXIT_SOME_MISSING:
        raise PicksIncomplete(f"{command[0]} could not take every file of run {run} (it names them above): run the command again")
    raise PicksRefused(f"{command[0]} refused (exit {completed.returncode}): check its settings, its token and that the server answers")


def kind_of(path):
    suffix = path.suffix.lower()
    if suffix in MODEL_SUFFIXES:
        return KIND_MODEL
    return KIND_AUDIO if suffix in AUDIO_SUFFIXES else KIND_IMAGE


def _unusable_key(provenance):
    """The first key of what an Accept needs that the provenance lacks or holds as something else, None when all are usable."""
    subject, seed, preset, data = (provenance.get(key) for key in ("subject", "seed", "preset", "presetData"))
    for key, ok in (("subject", isinstance(subject, str)), ("seed", type(seed) is int and seed >= 0),
                    ("preset", isinstance(preset, str) and bool(preset)), ("presetData", isinstance(data, dict))):
        if not ok:
            return key
    return None


def _relative_parts(text):
    """The parts of a `/`-separated relative path that cannot leave the folder it is put under, None for anything else."""
    if not isinstance(text, str) or any(character in text for character in ("\\", ":", "\0")):
        return None
    parts = text.split("/")
    return None if any(part in ("", ".", "..") for part in parts) else parts


class ModelSource:
    """Where the models of picked pictures are looked for: the store of this machine by the path a picture records, or, with
    `folder`, any file under it at any depth that has the model's name, else any `.glb` there with its sha256."""

    def __init__(self, folder=None):
        self.folder = None if folder is None else Path(folder)
        if self.folder is not None and not self.folder.is_dir():
            raise PicksRefused(f"there is no folder of models at {self.folder}")
        self._by_name = None

    def locate(self, record):
        """The model of the `modelFile` of a picture's sidecar; it comes from the server, so its name and path are checked. A
        ValueError says why there is none."""
        record = record if isinstance(record, dict) else {}
        name, sha256 = record.get("file"), record.get("sha256")
        parts = _relative_parts(name)
        if parts is None or len(parts) != 1 or Path(name).suffix.lower() != artgen_model.MODEL_SUFFIX or not isinstance(sha256, str):
            raise ValueError(f"its '{MODEL_FILE_KEY}' does not name a {artgen_model.MODEL_SUFFIX} with its sha256")
        try:
            candidates, looked = self._in_store(name, record.get("path")) if self.folder is None else self._in_folder(name, sha256)
            if not candidates:
                raise ValueError(f"the model is not there: {looked}")
            for candidate in candidates:
                if artgen_store.file_sha256(candidate) == sha256:
                    return candidate
        except OSError as error:
            raise ValueError(f"the model cannot be read: {error}") from error
        found = ", ".join(str(candidate) for candidate in candidates)
        raise ValueError(f"the model is changed, its sha256 is not the one the picture records: {found}")

    def _in_store(self, name, path):
        parts = _relative_parts(path)
        if parts is None or parts[-1] != name:
            raise ValueError(f"its '{MODEL_FILE_KEY}.path' {path!r} is no path of {name} into the model store: name the folder of "
                             "the models with --models")
        store = artgen_store.root()
        model = store.joinpath(*parts)
        if not model.is_file():
            return [], f"{model} (or name a folder that holds it with --models)"
        if not artgen_store.inside(model, os.path.realpath(store)):
            raise ValueError(f"{model} leads out of the model store")
        return [model], str(model)

    def _in_folder(self, name, sha256):
        if self._by_name is None:
            self._by_name = {}
            for file in sorted(self.folder.rglob("*")):
                if file.is_file():
                    self._by_name.setdefault(file.name, []).append(file)
        found = self._by_name.get(name)
        if not found:  # the archive of the picks (ci_pack.py) calls a model by its pick's name, so only the hash finds it
            found = [file for files in self._by_name.values() for file in files
                     if file.suffix.lower() == artgen_model.MODEL_SUFFIX and artgen_store.file_sha256(file) == sha256]
        return found, f"no file named {name} under {self.folder}, nor a {artgen_model.MODEL_SUFFIX} with its sha256"


def _stock_command(model):
    """The command that takes a model nobody generated here: who made it and on what terms only the person knows."""
    script = Path(__file__).resolve().with_name("artgen.py")
    return (f'python "{script}" stock "{model}" --app-root <app> --name <name> --title <title> --author <author> --source <url> '
            "--licence <licence> --exe <the app's Debug editor>")


def _model_pick(picture, provenance_path, provenance, models):
    """The pick of the model a picture shows; the picture's sidecar is the model's provenance with `modelFile` added, so it is the
    provenance the Accept gets."""
    try:
        model = models.locate(provenance[MODEL_FILE_KEY])
    except ValueError as error:
        raise ModelNotTaken(f"{picture}: {error}") from error
    unusable = _unusable_key(provenance)
    if unusable:
        raise ModelNotTaken(f"{picture}: the model {model} has no generation provenance (no usable '{unusable}'), so it is taken "
                            f"as somebody's model: {_stock_command(model)}")
    declared = provenance.get("kind", KIND_MODEL)
    if declared != KIND_MODEL:
        raise ModelNotTaken(f"{picture}: it pictures a model but its provenance says '{declared}'")
    return Pick(model, provenance_path, provenance, KIND_MODEL, provenance["subject"], provenance["seed"], provenance["preset"],
                provenance["presetData"], picture)


def read_pick(path, models=None):
    """The pick of a downloaded file; `models` is the ModelSource for a picture of a model, the store by default."""
    provenance_path = path.with_name(path.stem + artgen_service.PROVENANCE_SUFFIX)
    problem = f"{path}: the pick has no provenance: it was not made by tools/artgen"
    try:
        provenance = json.loads(provenance_path.read_text(encoding="utf-8"))
    except (OSError, ValueError) as error:
        raise PicksRefused(f"{problem} ({provenance_path.name}: {error})") from error
    if not isinstance(provenance, dict):
        raise PicksRefused(f"{problem} ({provenance_path.name} is not an object)")
    kind = kind_of(path)
    if kind == KIND_IMAGE and MODEL_FILE_KEY in provenance:
        return _model_pick(path, provenance_path, provenance, models or ModelSource())
    unusable = _unusable_key(provenance)
    if unusable:
        raise PicksRefused(f"{problem} (its provenance has no usable '{unusable}')")
    declared = provenance.get("kind", kind)
    if declared != kind:
        raise PicksRefused(f"{path}: the file is {kind} but its provenance says '{declared}'")
    return Pick(path, provenance_path, provenance, kind, provenance["subject"], provenance["seed"], provenance["preset"],
                provenance["presetData"])


def is_raw(path):
    """The generator's own file of a cleaned model: its hash is in the cleaned file's provenance, so it is no pick."""
    return path.name.lower().endswith(artgen_service.RAW_SUFFIX)


def _one_per_model(picks):
    """`picks` without the mark on a model whose picture is marked as well."""
    pictured = {artgen_store.file_sha256(pick.path) for pick in picks if pick.picture}
    return [pick for pick in picks
            if pick.picture or pick.kind != KIND_MODEL or artgen_store.file_sha256(pick.path) not in pictured]


def find(folder, models=None):
    """Every picture, sound and model under `folder` at any depth with its provenance, by path (the order of every later step and of
    `--name`); a picture of a model is that model, taken from the folder `models`, without it from the store. A PicksRefused names
    the file that lacks a usable provenance, every picture whose model cannot be taken, or says that the folder holds no pick."""
    root = Path(folder)
    suffixes = IMAGE_SUFFIXES + AUDIO_SUFFIXES + MODEL_SUFFIXES
    files = sorted((path for path in root.rglob("*") if path.is_file() and path.suffix.lower() in suffixes and not is_raw(path)),
                   key=lambda path: path.relative_to(root).as_posix())
    if not files:
        raise PicksRefused(f"{root} holds no picked picture, sound or model")
    source = ModelSource(models)
    picks, not_taken = [], []
    for path in files:
        try:
            picks.append(read_pick(path, source))
        except ModelNotTaken as error:
            not_taken.append(str(error))
    if not_taken:
        raise PicksRefused("\n  ".join([f"the model cannot be taken for {len(not_taken)} of the picks:", *not_taken]))
    return _one_per_model(picks)


def derive_names(picks, taken):
    """A name per pick that neither the batch nor `taken` has (compared without case: a file system may not tell them apart). A file
    whose provenance has the `name` of a listed object takes it, then `<name>_2` and on; any other takes `<stem>_<n>`, the stem
    the slug of its subject and `n` from 1."""
    used = {name.casefold() for name in taken}
    names = []
    for pick in picks:
        stem = artgen_service.slug(pick.subject)
        number = 1
        named = pick.provenance.get("name")
        bare = False
        if isinstance(named, str) and NAME_PATTERN.fullmatch(named):
            stem = named
            bare = not artgen_store.is_device_name(named)  # a device's name is taken only with a number
        while True:
            tail = "" if bare and number == 1 else f"_{number}"
            name = stem[:MAX_NAME_LENGTH - len(tail)] + tail
            if name.casefold() not in used:
                break
            number += 1
        used.add(name.casefold())
        names.append(name)
    return names


def check_names(names, picks, taken, replace=False):
    """The names of `--name a,b,c` as the list to use: one per pick in the order of `find`, each a name the editor accepts, none
    twice, none that the app already has unless `replace`. A PicksRefused otherwise."""
    if len(names) != len(picks):
        raise PicksRefused(f"{len(picks)} picks need {len(picks)} names, got {len(names)}")
    held = {name.casefold() for name in taken}
    seen = set()
    for name, pick in zip(names, picks):
        if not NAME_PATTERN.fullmatch(name) or artgen_store.is_device_name(name):
            raise PicksRefused(f"'{name}' is not a name: 1 to {MAX_NAME_LENGTH} of A-Z a-z 0-9 _ -, no Windows device name")
        if name.casefold() in seen:
            raise PicksRefused(f"the name '{name}' is given twice")
        seen.add(name.casefold())
        if name.casefold() in held and not replace:
            raise PicksRefused(f"'{name}' is already in the app ({pick.path.name} would replace it): pick another name or pass --replace")
    return list(names)


def taken_names(app_root):
    """What the app already calls its sprites and the pictures, sounds and models of `assets/artgen`: the sprite names of
    `config/TextureLibrary.xml` and the stems of `assets/artgen/*.png`, `*.wav` and `*.glb`."""
    root = Path(app_root)
    names = set()
    library = root / LIBRARY_FILE
    if library.is_file():
        try:
            tree = ElementTree.parse(library)
        except (ElementTree.ParseError, OSError) as error:
            raise PicksRefused(f"{library} cannot be read: {error}") from error
        names.update(sprite.get("name") for sprite in tree.iter("sprite") if sprite.get("name"))
    folder = root / ASSETS_FOLDER
    if folder.is_dir():
        names.update(path.stem for path in folder.iterdir() if path.suffix.lower() in ACCEPTED_SUFFIXES)
    return names
