"""
The picks of a CI run on this machine (tools/artgen/ci/CLAUDE.md): `fetch()` has `bagi-ci` download them, `find()` reads what it laid
down, the name functions give each pick the name it takes into the game. Standard library only.

`bagi-ci picks <run> --into <folder>` lays `<folder>/<job>/<artifact>/<path>` with the provenance `<name>.artgen.json` beside each
file; the token, Google Drive and the sha256 check are the program's own, nothing of them is here and there is no HTTP. Every name
that reaches the editor's Accept is checked here first, because the editor would replace a sprite of the same name without a word.
"""

import json
import re
import shutil
import subprocess
import xml.etree.ElementTree as ElementTree
from dataclasses import dataclass
from pathlib import Path

import artgen_model
import artgen_service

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
NAME_PATTERN = re.compile(r"[A-Za-z0-9_-]{1,64}")
LIBRARY_FILE = Path("config") / "TextureLibrary.xml"
ASSETS_FOLDER = Path("assets") / "artgen"
ACCEPTED_SUFFIXES = (".png", ".wav", artgen_model.MODEL_SUFFIX)


class PicksError(Exception):
    """Something about the picks that stops the work (a message for the person)."""


class PicksRefused(PicksError):
    """What the person has to change first: no `bagi-ci` or settings, files not made by tools/artgen, a name that is not allowed."""


class PicksIncomplete(PicksError):
    """The program could not take every file; running the command again takes the rest."""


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


def read_pick(path):
    provenance_path = path.with_name(path.stem + artgen_service.PROVENANCE_SUFFIX)
    problem = f"{path}: the pick has no provenance: it was not made by tools/artgen"
    try:
        provenance = json.loads(provenance_path.read_text(encoding="utf-8"))
    except (OSError, ValueError) as error:
        raise PicksRefused(f"{problem} ({provenance_path.name}: {error})") from error
    if not isinstance(provenance, dict):
        raise PicksRefused(f"{problem} ({provenance_path.name} is not an object)")
    subject, seed, preset, data = (provenance.get(key) for key in ("subject", "seed", "preset", "presetData"))
    for key, ok in (("subject", isinstance(subject, str)), ("seed", type(seed) is int and seed >= 0),
                    ("preset", isinstance(preset, str) and bool(preset)), ("presetData", isinstance(data, dict))):
        if not ok:
            raise PicksRefused(f"{problem} (its provenance has no usable '{key}')")
    kind = kind_of(path)
    declared = provenance.get("kind", kind)
    if declared != kind:
        raise PicksRefused(f"{path}: the file is {kind} but its provenance says '{declared}'")
    return Pick(path, provenance_path, provenance, kind, subject, seed, preset, data)


def is_raw(path):
    """The generator's own file of a cleaned model: its hash is in the cleaned file's provenance, so it is no pick."""
    return path.name.lower().endswith(artgen_service.RAW_SUFFIX)


def find(folder):
    """Every picture, sound and model under `folder` at any depth with its provenance, by path (the order of every later step and of
    `--name`). A PicksRefused names the file that lacks a usable provenance, or says that the folder holds no pick."""
    root = Path(folder)
    suffixes = IMAGE_SUFFIXES + AUDIO_SUFFIXES + MODEL_SUFFIXES
    files = sorted((path for path in root.rglob("*") if path.is_file() and path.suffix.lower() in suffixes and not is_raw(path)),
                   key=lambda path: path.relative_to(root).as_posix())
    if not files:
        raise PicksRefused(f"{root} holds no picked picture, sound or model")
    return [read_pick(path) for path in files]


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
        bare = isinstance(named, str) and NAME_PATTERN.fullmatch(named) is not None
        if bare:
            stem = named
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
    twice, none that the game already has unless `replace`. A PicksRefused otherwise."""
    if len(names) != len(picks):
        raise PicksRefused(f"{len(picks)} picks need {len(picks)} names, got {len(names)}")
    held = {name.casefold() for name in taken}
    seen = set()
    for name, pick in zip(names, picks):
        if not NAME_PATTERN.fullmatch(name):
            raise PicksRefused(f"'{name}' is not a name: 1 to {MAX_NAME_LENGTH} of A-Z a-z 0-9 _ -")
        if name.casefold() in seen:
            raise PicksRefused(f"the name '{name}' is given twice")
        seen.add(name.casefold())
        if name.casefold() in held and not replace:
            raise PicksRefused(f"'{name}' is already in the game ({pick.path.name} would replace it): pick another name or pass --replace")
    return list(names)


def taken_names(game_root):
    """What the game already calls its sprites and the pictures, sounds and models of `assets/artgen`: the sprite names of
    `config/TextureLibrary.xml` and the stems of `assets/artgen/*.png`, `*.wav` and `*.glb`."""
    root = Path(game_root)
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
