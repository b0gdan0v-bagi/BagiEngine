"""
The Gemini provider (tools/artgen/gemini/CLAUDE.md, "The provider"): the check of its part of a preset, what a job asks the API,
what a call costs and what its answer becomes on disk. The calls themselves are artgen_gemini_api.py's. Standard library only.
"""

import math
from dataclasses import dataclass

import artgen_cutout
import artgen_preset
import artgen_reference
from artgen_gemini_api import FACTS, GeminiClient
from artgen_generators import (
    SIZE_INPUTS, Capabilities, Cost, GenerationError, Generator, Image, Output, ProviderSpec, RequestError, Session,
)

NAME = "gemini"

# The keys of a preset's "params"
BACKGROUND = "background"
KEY_COLOUR = "keyColour"
THINKING = "thinking"
TRANSPARENT = "transparent"
OPAQUE = "opaque"
CHOICES = {BACKGROUND: (TRANSPARENT, OPAQUE), KEY_COLOUR: artgen_cutout.KEYS, THINKING: tuple(FACTS["thinkingLevels"])}
# The model's own thinking default is dearer than the lowest level
DEFAULTS = {BACKGROUND: TRANSPARENT, KEY_COLOUR: artgen_cutout.GREEN, THINKING: "minimal"}
DEFAULT_SIZE = (1024, 1024)
NAMED_SIZES = 3  # how many a refusal of a size names

# What a transparent picture asks for beside the prompt: the cut-out needs a flat key around the object and none of its hue on it
KEY_COLOURS = {artgen_cutout.GREEN: ("green", "#00FF00"), artgen_cutout.MAGENTA: ("magenta", "#FF00FF")}
KEY_INSTRUCTION = (
    "Put the subject on a flat, solid, pure {colour} background ({code}) that fills the picture all around it, with a margin on "
    "every side. The background is one even colour with no shadow, no gradient and no texture, and no {colour} appears on the "
    "subject itself."
)
# The API has no field for what a picture sent along is for, so words say it
MODE_INSTRUCTIONS = {
    "init": (
        "Redraw the attached picture as described above: keep its subject, composition and pose, and change what the description "
        "asks for."
    ),
    artgen_reference.KIND_STYLE: (
        "What is attached shows a style only: make a new picture of the subject described above in that style (palette, line, "
        "shading, material and level of detail). Do not copy an attached picture or its subject."
    ),
    artgen_reference.KIND_STRUCTURE: (
        "Keep the shape and the outline of what the attached picture shows: the same silhouette, proportions, pose and place in the "
        "frame. Colours, material and detail come from the description above."
    ),
}
# Beside the key instruction when pictures are attached: their own backgrounds must not win over the key
KEY_OVER_REFERENCES = "This background replaces any background of an attached picture."
# By the extension a reference picture's first bytes gave it (artgen_reference.resolve_image)
MIME_TYPES = {".png": "image/png", ".jpg": "image/jpeg", ".webp": "image/webp"}

# What a call may cost beside its picture, in tokens at the facts' prices, so that the estimate stays above the bill: the prompt,
# the thinking and any text answered, by the thinking level; and each picture sent along
THINKING_ALLOWANCE_TOKENS = {"minimal": 1000, "medium": 4000, "high": 16000}
PICTURE_ALLOWANCE_TOKENS = 2000

IMAGE_MODALITY = "image"
SAID_CHARS = 500  # how much of the model's text an error repeats


def _sizes():
    sizes = {}
    for image_size, tier in FACTS["imageSizes"].items():
        for ratio, (width, height) in FACTS["aspectRatios"].items():
            sizes[(width * tier["scale"], height * tier["scale"])] = (ratio, image_size)
    return sizes


SIZES = _sizes()  # (width, height) -> (the API's aspect ratio, its image size)

CAPABILITIES = Capabilities(
    kinds=(artgen_preset.KIND_IMAGE,),
    reference_modes=tuple(MODE_INSTRUCTIONS),
    reference_weight=False,
    max_references=FACTS["input"]["maxPictures"],
    negative=False,
    seed_reproduces=False,
    alpha_output=True,  # by the cut-out of a key background
    sizes=tuple(SIZES),
    local_setup=False,
)


@dataclass(frozen=True)
class GeminiSettings:
    """The provider's part of a preset, with every default filled in."""

    size: tuple = DEFAULT_SIZE
    background: str = DEFAULTS[BACKGROUND]
    key_colour: str = DEFAULTS[KEY_COLOUR]
    thinking: str = DEFAULTS[THINKING]


def nearest_sizes(width, height):
    """The sizes made that are nearest to the one asked: by shape first, then by area."""

    def distance(size):
        return abs(math.log(size[0] * height / (size[1] * width))), abs(math.log(size[0] * size[1] / (width * height)))

    return sorted(SIZES, key=distance)[:NAMED_SIZES]


class GeminiSpec(ProviderSpec):
    name = NAME
    title = "Gemini"
    capabilities = CAPABILITIES

    def check_preset(self, data, label, game_root=None):
        if data.get("negative"):
            raise artgen_preset.PresetError(f"{label}: the provider '{NAME}' has no negative prompt: describe the scene positively in "
                                            "\"prompt\" and remove \"negative\"")
        size = tuple(data.get("size") or DEFAULT_SIZE)
        if size not in SIZES:
            nearest = ", ".join(f"{width}x{height}" for width, height in nearest_sizes(*size))
            raise artgen_preset.PresetError(f"{label}: the provider '{NAME}' makes no size {size[0]}x{size[1]} and rescales nothing "
                                            f"(the nearest it makes: {nearest})")
        kind, _ = super().check_preset(data, label, game_root)
        values = {**DEFAULTS, **data.get("params", {})}
        for key, choices in CHOICES.items():
            if values[key] not in choices:
                raise artgen_preset.PresetError(f"{label}: \"{key}\" must be one of {', '.join(choices)}")
        return kind, GeminiSettings(size, values[BACKGROUND], values[KEY_COLOUR], values[THINKING])

    def inputs(self):
        sizes = {key: {"default": value} for key, value in zip(SIZE_INPUTS, DEFAULT_SIZE)}
        return {**sizes, **{key: {"default": DEFAULTS[key], "choices": list(choices)} for key, choices in CHOICES.items()}}


SPEC = GeminiSpec()


def sent_prompt(prompt, settings, mode=None):
    """What the model is asked: the job's prompt, with pictures what their reference `mode` makes of them, and for a transparent
    picture the key background, last so that it holds over the pictures."""
    parts = [prompt]
    if mode:
        parts.append(MODE_INSTRUCTIONS[mode])
    if settings.background == TRANSPARENT:
        colour, code = KEY_COLOURS[settings.key_colour]
        key = KEY_INSTRUCTION.format(colour=colour, code=code)
        parts.append(f"{key} {KEY_OVER_REFERENCES}" if mode else key)
    return "\n\n".join(parts)


def inline_pictures(references):
    """A job's reference pictures as the API takes them, (mime type, bytes) in order; refused when one request cannot hold them."""
    total, most = sum(len(picture.data) for picture in references), FACTS["input"]["maxInlineBytes"]
    if total > most:
        raise RequestError(f"the reference pictures are {total} bytes together: one request to Gemini holds {most} at most (use fewer "
                           "or smaller pictures)")
    return [(MIME_TYPES[picture.extension], picture.data) for picture in references]


def _usd(tokens, price):
    return tokens * FACTS["prices"][price] / FACTS["prices"]["perTokens"]


def estimate_of(settings, pictures=0):
    """The most one call is expected to cost, in USD; `pictures` are sent with the prompt."""
    image = FACTS["imageSizes"][SIZES[settings.size][1]]["outputTokens"]
    return (_usd(image, "outputImage") + _usd(THINKING_ALLOWANCE_TOKENS[settings.thinking], "outputText")
            + _usd(pictures * PICTURE_ALLOWANCE_TOKENS, "input"))


def _count(value):
    return value if type(value) is int and value >= 0 else None


def price_of(usage, pictures):
    """The USD of the tokens a call used (the API's `usage`), or None when it does not say them well enough to price: the totals of
    input and output, and with `pictures` in the answer the output tokens of the images, which cost more than text."""
    sent, made = _count(usage.get("total_input_tokens")), _count(usage.get("total_output_tokens"))
    thought = _count(usage.get("total_thought_tokens", 0))
    modalities = usage.get("output_tokens_by_modality", [])
    if sent is None or made is None or thought is None or not isinstance(modalities, list):
        return None
    drawn = [_count(entry.get("tokens")) for entry in modalities
             if isinstance(entry, dict) and str(entry.get("modality")).lower() == IMAGE_MODALITY]
    if None in drawn or sum(drawn) > made or (pictures and not sum(drawn)):
        return None
    return _usd(sent, "input") + _usd(sum(drawn), "outputImage") + _usd(made - sum(drawn) + thought, "outputText")


def _no_picture(answer):
    message = f"Gemini made no picture: status '{answer.status or 'none'}'"
    if answer.error_code:
        message += f", {answer.error_code}"
    if answer.error_message:
        message += f": {answer.error_message[:SAID_CHARS]}"
    if answer.text:
        message += f"; the model said: {answer.text[:SAID_CHARS]}"
    return message


class GeminiSession(Session):
    def __init__(self, client, job):
        self.client = client
        self.settings = job.settings
        self.pictures = inline_pictures(job.references)
        self.prompt = sent_prompt(job.prompt, job.settings, job.references[0].mode if job.references else None)

    def estimate(self):
        return estimate_of(self.settings, len(self.pictures))

    def run(self, seed, on_progress=None, cancel=None):
        """One call, which tells no progress. The seed is not sent (the API promises nothing for one): it only names the file."""
        ratio, image_size = SIZES[self.settings.size]
        answer = self.client.create(self.prompt, self.pictures, aspect_ratio=ratio, image_size=image_size,
                                    thinking=self.settings.thinking)
        amount = price_of(answer.usage, len(answer.images))
        cost = Cost(self.estimate() if amount is None else amount, answer.usage, estimated=amount is None)
        if not answer.images:
            raise GenerationError(_no_picture(answer), cost=cost)
        try:
            picture = artgen_cutout.read_picture(answer.images[-1].data)
            if self.settings.background == TRANSPARENT:
                data = artgen_cutout.cut_out(picture, self.settings.key_colour)
            else:
                data = artgen_cutout.encode_png(*picture)
        except artgen_cutout.CutoutError as error:
            raise GenerationError(f"Gemini's picture (interaction '{answer.id}') cannot be decoded: {error}", cost=cost) from error
        model = answer.model or FACTS["model"]
        provenance = {"model": model, "models": {"model": [model]}, "sentPrompt": self.prompt, "interaction": answer.id}
        return Output([Image(data, f"{NAME}_{seed}.png")], provenance, cost)


class GeminiGenerator(Generator):
    name = NAME

    def __init__(self, client=None):
        self.client = client or GeminiClient()

    def status(self):
        return self.client.status()

    def info(self):
        return {"name": self.name, "version": FACTS["apiRevision"], "url": self.client.base_url}

    def price(self, settings=None, pictures=0):
        return estimate_of(settings or GeminiSettings(), pictures)

    def open(self, job):
        return GeminiSession(self.client, job)
