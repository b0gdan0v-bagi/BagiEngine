"""
The reference of a run (tools/artgen/CLAUDE.md, "Presets"): what a `reference` says, its modes and the reading of its pictures.
`reference` is {"mode": "init", "image": "<path>", "weight": 0.4}, a style one optionally with "moreImages": ["<path>", ...]; a
mode is a key of `MODES`. A model preset's one mode is {"mode": "source", "image": "<path>"}, the picture the model is made from,
which has no weight. What a provider takes of it is its spec's capabilities; how it runs a mode is the provider's.

This module and `artgen_preset` use each other only inside functions, so either can be imported first; `artgen_providers` builds
on this module and is imported where it is used.
"""

import hashlib
from dataclasses import dataclass
from pathlib import Path

import artgen_preset

# The key of the pictures beside `image`
MORE_IMAGES_KEY = "moreImages"
REFERENCE_KEYS = ("mode", "image", "weight", MORE_IMAGES_KEY)
MAX_REFERENCE_BYTES = 16 * 1024 * 1024
# Where an engine preset may also name a picture by an absolute path
ENGINE_ASSETS = Path(__file__).resolve().parents[2] / "assets"
# The first bytes that make a file a picture every provider reads, by what it is and not by its name: (offset, bytes, extension)
IMAGE_MAGIC = (
    (0, b"\x89PNG\r\n\x1a\n", ".png"),
    (0, b"\xff\xd8\xff", ".jpg"),
)
WEBP_RIFF = b"RIFF"
WEBP_TAG = b"WEBP"
WEBP_TAG_OFFSET = 8


@dataclass(frozen=True)
class Mode:
    weight_input: str | None = None  # the workflow input that takes the weight; None: the mode has no weight
    default_weight: float | None = None
    weight_range: tuple | None = None  # the open interval a weight lies in
    to_input: object = None  # weight -> the value of weight_input
    kind: object = None  # the generator kind the mode needs beyond the preset's own (the `kinds` of its status); None: none
    of_model: bool = False  # a mode of a model preset; the others are an image preset's


KIND_STYLE = "style"
KIND_STRUCTURE = "structure"

# A mode that needs more than the image models names that kind in `kind`; the ComfyUI provider refuses it when the status of its
# server lacks the kind.
# `init` starts from the picture instead of from noise: the sampler's denoise is the part of the picture that is redrawn.
# `style` starts from noise: the weight is the IP-Adapter's own `weight` (its node takes -1 to 5; a negative one inverts the style,
# which is no mode of ours).
# `structure` starts from noise and holds the picture's edges through a ControlNet: the weight is its `strength` (the node takes 0 to
# 10; above 2 only breaks the picture).
# `source` is what a model is made from in place of a text: nothing is mixed with the picture, so there is nothing to weigh.
MODES = {
    "init": Mode(weight_input="denoise", default_weight=0.4, weight_range=(0.0, 1.0), to_input=lambda weight: 1.0 - weight),
    "style": Mode(weight_input="adapter_weight", default_weight=0.8, weight_range=(0.0, 2.0), to_input=lambda weight: weight, kind=KIND_STYLE),
    "structure": Mode(weight_input="control_strength", default_weight=0.8, weight_range=(0.0, 2.0), to_input=lambda weight: weight, kind=KIND_STRUCTURE),
    "source": Mode(of_model=True),
}


class ReferenceImageError(Exception):
    """A reference picture that cannot be used; the message names the path and the reason."""


@dataclass(frozen=True)
class ResolvedImage:
    data: bytes
    sha256: str
    extension: str


def _is_number(value):
    return type(value) in (int, float)


def _is_path(value):
    return isinstance(value, str) and bool(value)


def _more_images(data, mode, label, spec):
    """The paths of "moreImages", which only a style takes and only as far as the provider takes pictures."""
    where = f"{label}: \"reference.{MORE_IMAGES_KEY}\""
    if mode != KIND_STYLE:
        raise artgen_preset.PresetError(f"{where} is for the mode '{KIND_STYLE}' only: '{mode}' starts from the one \"image\"")
    most = None if spec is None else spec.capabilities.max_references
    if most is not None and most <= 1:
        raise artgen_preset.PresetError(f"{where}: the provider '{spec.name}' takes one reference picture")
    paths = data[MORE_IMAGES_KEY]
    if not isinstance(paths, list) or not all(_is_path(path) for path in paths):
        raise artgen_preset.PresetError(f"{where} must be a list of paths of pictures")
    if most is not None and len(paths) > most - 1:
        raise artgen_preset.PresetError(f"{where} names {len(paths)} pictures: the provider '{spec.name}' takes {most - 1} beside "
                                        "\"image\" at most")
    return list(paths)


def parse_reference(data, label, spec=None):
    """Checks a `reference` and returns {"mode", "image", "weight"} with the default weight filled in, and "moreImages" when it
    names any. `spec` (an artgen_generators.ProviderSpec) holds it to what that provider takes: its modes, how many pictures, and
    a weight; without a spec only the shape is checked. A mode without a weight and a provider without weights refuse a written one
    and return None. `label` names the owner (a preset file, the request) in every error; the pictures themselves are
    `resolve_image`'s."""
    if not isinstance(data, dict):
        raise artgen_preset.PresetError(f"{label}: \"reference\" must be an object {{\"mode\", \"image\", \"weight\"}}")
    for key in data:
        if key not in REFERENCE_KEYS:
            raise artgen_preset.PresetError(f"{label}: \"reference\" has no key '{key}' (it has: {', '.join(REFERENCE_KEYS)})")
    mode = data.get("mode")
    if not isinstance(mode, str) or mode not in MODES:
        raise artgen_preset.PresetError(f"{label}: \"reference.mode\" must be one of {', '.join(MODES)}")
    if spec is not None:
        spec.check_reference_mode(mode, label)
    image = data.get("image")
    if not _is_path(image):
        raise artgen_preset.PresetError(f"{label}: \"reference.image\" must be the path of a picture")
    more = _more_images(data, mode, label, spec) if MORE_IMAGES_KEY in data else []
    if MODES[mode].weight_input is None:
        if "weight" in data:
            raise artgen_preset.PresetError(f"{label}: the reference mode '{mode}' has no weight: remove \"reference.weight\"")
        weight = None
    elif spec is not None and not spec.capabilities.reference_weight:
        if "weight" in data:
            raise artgen_preset.PresetError(f"{label}: the provider '{spec.name}' has no reference weight: remove \"reference.weight\"")
        weight = None
    else:
        weight = data.get("weight", MODES[mode].default_weight)
        low, high = MODES[mode].weight_range
        if not _is_number(weight) or not low < weight < high:
            raise artgen_preset.PresetError(f"{label}: \"reference.weight\" of the mode '{mode}' must be a number above {low} and below {high}")
        weight = float(weight)
    reference = {"mode": mode, "image": image, "weight": weight}
    if more:
        reference[MORE_IMAGES_KEY] = more
    return reference


def is_of_model(data):
    """True for a `reference`, unchecked, whose mode is a model preset's."""
    mode = data.get("mode") if isinstance(data, dict) else None
    return isinstance(mode, str) and mode in MODES and MODES[mode].of_model


def images_of(reference):
    """The paths of a parsed reference's pictures, in the order a provider gets them."""
    return (reference["image"], *reference.get(MORE_IMAGES_KEY, ()))


def reference_of(preset, request_reference):
    """The reference of a run: the request's replaces the preset's whole (no key-by-key merge); None when neither has one. The
    mode must be one of the preset's kind; a sound has none."""
    import artgen_providers  # a provider's module builds on this one

    if request_reference is not None:
        spec = artgen_providers.spec_of(preset.provider, "the request")
        reference = parse_reference(request_reference, "the request", spec)
    else:
        reference = preset.reference
    if reference is None:
        return None
    mode = reference["mode"]
    if preset.kind != (artgen_preset.KIND_MODEL if MODES[mode].of_model else artgen_preset.KIND_IMAGE):
        names = {artgen_preset.KIND_AUDIO: "a sound", artgen_preset.KIND_IMAGE: "an image", artgen_preset.KIND_MODEL: "a model"}
        raise artgen_preset.PresetError(f"the preset '{preset.name}' makes {names[preset.kind]}, which has no reference mode '{mode}'")
    return reference


def _image_extension(head):
    for offset, magic, extension in IMAGE_MAGIC:
        if head[offset:offset + len(magic)] == magic:
            return extension
    if head[:len(WEBP_RIFF)] == WEBP_RIFF and head[WEBP_TAG_OFFSET:WEBP_TAG_OFFSET + len(WEBP_TAG)] == WEBP_TAG:
        return ".webp"
    return None


def _preset_path(app_root, image, preset):
    """The file an absolute path written by a preset names. A preset is content, and a project may be somebody else's: it reads no
    further than the app root (an engine preset also the engine's assets), judged by where the path ends up."""
    roots = [Path(app_root)] if app_root else []
    if preset.source == artgen_preset.SOURCE_ENGINE:
        roots.append(ENGINE_ASSETS)
    # resolve() raises on a NUL, and no file has one in its name
    if "\0" not in image:
        path = Path(image).resolve()
        if any(path.is_relative_to(root.resolve()) for root in roots):
            return path
    raise ReferenceImageError(f"the preset '{preset.name}' names the reference image '{image}', which is not inside the app: "
                              "copy it into the app, or pick it in the Reference slot")


def _image_path(app_root, image, preset):
    """The file `image` names. A relative path is read from the app root and may never leave it: a request of the control API
    chooses it, and what it names is sent to another program. The `..` segments are refused by name, a link out of the root and
    a drive-relative path by where they end up. An absolute path is taken as it is unless a preset wrote it (_preset_path). A
    path that starts with two slashes (UNC and device paths) is refused: reading it would make Windows connect to a host the
    client picked."""
    if image.replace("\\", "/").startswith("//"):
        raise ReferenceImageError(f"the reference image '{image}' is a network or device path; name a local file")
    candidate = Path(image)
    if candidate.is_absolute():
        return candidate if preset is None else _preset_path(app_root, image, preset)
    if not app_root:
        raise ReferenceImageError(f"the reference image '{image}' is relative and there is no app root to read it from")
    if candidate.drive or candidate.root or "\\" in image or "\0" in image or ".." in image.split("/"):
        raise ReferenceImageError(f"the reference image '{image}' must be a '/'-separated path under the app root, without '..', or an absolute path")
    root = Path(app_root).resolve()
    path = (root / candidate).resolve()
    if not path.is_relative_to(root):
        raise ReferenceImageError(f"the reference image '{image}' is outside the app root")
    return path


def resolve_image(app_root, image, preset=None):
    """Reads the picture of a reference: its bytes, their sha256 and the extension its first bytes give (PNG, JPEG or WebP, whatever the
    name says). `preset` is the artgen_preset.Preset that wrote the path, None for a person's or a request's, which may name any
    local file. A refusal names the path and the reason (a ReferenceImageError) and reads no more than it needs to say it."""
    path = _image_path(app_root, image, preset)
    try:
        if not path.is_file():
            raise ReferenceImageError(f"the reference image '{image}' is not a file")
        size = path.stat().st_size
        if size > MAX_REFERENCE_BYTES:
            raise ReferenceImageError(f"the reference image '{image}' is {size} bytes; the limit is {MAX_REFERENCE_BYTES}")
        with path.open("rb") as stream:
            data = stream.read(MAX_REFERENCE_BYTES + 1)
    except OSError as error:
        raise ReferenceImageError(f"the reference image '{image}' cannot be read: {error}") from error
    if len(data) > MAX_REFERENCE_BYTES:
        raise ReferenceImageError(f"the reference image '{image}' is over {MAX_REFERENCE_BYTES} bytes")
    extension = _image_extension(data)
    if extension is None:
        raise ReferenceImageError(f"the reference image '{image}' is not a PNG, JPEG or WebP picture")
    return ResolvedImage(data, hashlib.sha256(data).hexdigest(), extension)


def weight_value(mode, weight):
    """The value of the mode's weight input for a weight."""
    return MODES[mode].to_input(weight)
