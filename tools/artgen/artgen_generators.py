"""
The provider-neutral interface of the generators behind the service (tools/artgen/CLAUDE.md, "Generators") and the fake one for
tests. The service makes a `Job` of a preset and a request, opens it on a generator and runs the session once per seed; what a
job becomes (a graph, a request to an API) is the provider's, and the provider's module is the only one that knows.
"""

import json
import struct
import zlib
from dataclasses import dataclass, field

import artgen_preset

# Inputs a preset sets by "size", not in "params"
SIZE_INPUTS = ("width", "height")


class GeneratorState:
    READY = "ready"
    NOT_RUNNING = "not_running"
    NOT_INSTALLED = "not_installed"
    # Of a provider that is asked over a network with the user's own account
    NO_KEY = "no_key"  # no key, or one the service refuses
    QUOTA = "quota"
    BILLING = "billing"
    OFFLINE = "offline"


@dataclass
class GeneratorStatus:
    state: str
    reason: str = ""
    details: dict = field(default_factory=dict)

    def to_json(self):
        return {"state": self.state, "reason": self.reason, "details": self.details}


@dataclass(frozen=True)
class Capabilities:
    """What a provider can do. The defaults are of one that can do nothing, so a provider states what it has."""

    kinds: tuple = ()
    reference_modes: tuple = ()  # keys of artgen_reference.MODES
    reference_weight: bool = False
    max_references: int = 0  # the most reference pictures of one job
    negative: bool = False
    seed_reproduces: bool = False  # the same job and seed give the same output again
    alpha_output: bool = False
    sizes: tuple | None = None  # the (width, height) it makes; None: any
    local_setup: bool = False  # installed, started and stopped on this machine (artgen_setup.py)

    def to_json(self):
        """For the editor; `sizes` is absent when any size is made."""
        sizes = {} if self.sizes is None else {"sizes": [list(size) for size in self.sizes]}
        return {
            "kinds": list(self.kinds),
            "referenceModes": list(self.reference_modes),
            "referenceWeight": self.reference_weight,
            "maxReferences": self.max_references,
            "negative": self.negative,
            "seedReproduces": self.seed_reproduces,
            "alphaOutput": self.alpha_output,
            "localSetup": self.local_setup,
            **sizes,
        }


@dataclass(frozen=True)
class JobReference:
    """A reference picture of a job: the bytes, so no provider reads the game's files."""

    data: bytes
    sha256: str
    extension: str
    mode: str
    weight: float | None  # None for a provider without weights


@dataclass
class Job:
    """What one request asks of a generator, the same for every image of it: only the seed differs."""

    kind: str
    prompt: str  # the final one, the subject in it
    negative: str = ""
    size: tuple | None = None  # (width, height); None: the provider's own
    params: dict = field(default_factory=dict)
    references: tuple = ()  # of JobReference
    file_prefix: str = "artgen"  # for a provider that names files of its own
    settings: object = None  # the provider's part of the preset, opaque to the service


@dataclass
class Image:
    """One output file of a run: an image, a sound or a model (the name's extension says which)."""

    data: bytes
    name: str  # the generator's own file name, for the log and the extension


@dataclass(frozen=True)
class Cost:
    """What one run() of a paid provider cost."""

    amount: float  # USD
    usage: dict = field(default_factory=dict)  # what the provider counted
    estimated: bool = False  # the amount is the estimate: the provider did not say what was used


@dataclass
class Output:
    """What one seed made."""

    images: list  # of Image
    # The provider's own keys of the provenance record; its "reference" keys go into the record's "reference"
    provenance: dict = field(default_factory=dict)
    cost: Cost | None = None  # of a paid session; None there: charged at the estimate


class RequestError(Exception):
    """A request that is refused before anything is made: by the service or by the provider."""


class GenerationError(Exception):
    """A run that failed. A paid session says what the failed call is charged: `billed=False` when it cannot have been billed (never
    sent, or refused), `cost` when the answer said what it cost; with neither it is charged at the estimate, as any other error is."""

    def __init__(self, message, billed=True, cost=None):
        super().__init__(message)
        self.billed = billed
        self.cost = cost


class Cancelled(Exception):
    pass


class ProviderSpec:
    """A provider as a preset knows it, usable without an instance or a network: what it can do, and the check of its part of a
    preset. This is a provider without workflows; a refusal is an artgen_preset.PresetError that names the preset."""

    name = ""
    title = ""
    capabilities = Capabilities()
    has_workflows = False

    def check_preset(self, data, label, game_root=None):
        """Checks the provider's part of a preset (`workflow`, `kind`, `size`, `negative`, `params`; the shapes of the last three are
        checked already) and returns (kind, settings): what it makes and what Job.settings carries to the provider, opaque to
        everything else."""
        if artgen_preset.WORKFLOW_KEY in data:
            raise artgen_preset.PresetError(f"{label}: the provider '{self.name}' has no workflows: remove \"{artgen_preset.WORKFLOW_KEY}\"")
        kind = data.get(artgen_preset.KIND_KEY, self.capabilities.kinds[0])
        self.check_kind(kind, label)
        if data.get("negative") and not self.capabilities.negative:
            raise artgen_preset.PresetError(f"{label}: the provider '{self.name}' has no negative prompt")
        size, sizes = data.get("size"), self.capabilities.sizes
        if size is not None and sizes is not None and tuple(size) not in sizes:
            offered = ", ".join(f"{width}x{height}" for width, height in sizes)
            raise artgen_preset.PresetError(f"{label}: the provider '{self.name}' makes no size {size[0]}x{size[1]} (it makes: {offered})")
        settable = [key for key in self.inputs() if key not in SIZE_INPUTS]
        for key in data.get("params", {}):
            if key not in settable:
                known = ", ".join(settable) or "none"
                raise artgen_preset.PresetError(f"{label}: the provider '{self.name}' has no input '{key}' (it has: {known})")
        return kind, None

    def check_kind(self, kind, label):
        if kind not in artgen_preset.KINDS:
            raise artgen_preset.PresetError(f"{label}: \"kind\" must be one of {', '.join(artgen_preset.KINDS)}")
        if kind not in self.capabilities.kinds:
            raise artgen_preset.PresetError(f"{label}: the provider '{self.name}' makes no {kind}")

    def check_reference_mode(self, mode, label):
        modes = self.capabilities.reference_modes
        if mode not in modes:
            has = ", ".join(modes) or "none"
            raise artgen_preset.PresetError(f"{label}: the provider '{self.name}' cannot run the reference mode '{mode}' (its modes: {has})")

    def check_preset_reference(self, mode, settings, label):
        """What only the settings check_preset returned can tell of the mode of a preset's own reference; the capabilities are
        artgen_reference.parse_reference's to hold it to."""

    def inputs(self):
        """What a preset's form offers for this provider, in the shape of artgen_comfyui.Workflow.describe's inputs:
        {name: {"default", "choices"?}}. Empty when the form comes from a workflow."""
        return {}


class Session:
    """A job opened on a generator."""

    def estimate(self):
        """The most one run() can cost, in USD; None: free. Asked before start()."""
        return None

    def start(self, status):
        """Called once, with the status of a ready generator and before anything is written: the refusals that need the status, and
        whatever the job sends once however many images it makes."""

    def run(self, seed, on_progress=None, cancel=None):
        """Blocks until the Output of `seed` is there; `on_progress(step, steps)` is called from the same thread, `cancel` (a
        threading.Event or anything with `is_set()`) stops it with `Cancelled`. A paid session gets no `cancel`: a call that may be
        billed is awaited."""
        raise NotImplementedError


class Generator:
    name = "generator"  # of the provider it runs
    unanswered = GeneratorState.OFFLINE  # the state a caller that cannot wait for status() reports before its first answer

    def serves(self, provider):
        """Whether it runs the jobs of the presets of a provider."""
        return provider == self.name

    def status(self):
        """May wait for a network, and is called from any thread, also while a run is in work."""
        raise NotImplementedError

    def info(self):
        """What goes into the provenance about the generator (name, version, address)."""
        return {"name": self.name}

    def price(self, settings=None, pictures=0):
        """The estimate of one file in USD, of a preset's `settings` (Job.settings; None: the default ones) with `pictures`
        reference pictures sent along; None: free. Answers without a network."""
        return None

    def open(self, job):
        """The Session of a job. Asked before the status: what is wrong with the job by the files alone is refused here."""
        raise NotImplementedError

    def choices(self):
        """The values the generator offers for its combo inputs, {node class: {input name: [values]}} (checkpoints, samplers, ...);
        {} when it cannot say. Asked when it becomes ready, not every poll."""
        return {}


def tiny_png(width, height, rgb):
    """A plain colour PNG (the fake generator's images): valid for any reader, a few hundred bytes."""
    row = b"\x00" + bytes(rgb) * width
    raw = zlib.compress(row * height)

    def chunk(kind, data):
        return struct.pack("!I", len(data)) + kind + data + struct.pack("!I", zlib.crc32(kind + data) & 0xFFFFFFFF)

    header = struct.pack("!IIBBBBB", width, height, 8, 2, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", raw) + chunk(b"IEND", b"")


GLB_MAGIC = 0x46546C67
GLB_JSON_CHUNK = 0x4E4F534A
GLB_BIN_CHUNK = 0x004E4942
GLTF_FLOAT = 5126
GLTF_UNSIGNED_SHORT = 5123


def tiny_glb(rgb):
    """A glTF binary of a tetrahedron in one colour (the fake generator's models): one JSON and one BIN chunk, so any reader takes it."""
    corners = ((0.0, 1.0, 0.0), (-0.8, 0.0, 0.5), (0.8, 0.0, 0.5), (0.0, 0.0, -0.9))
    indices = (0, 1, 2, 0, 2, 3, 0, 3, 1, 1, 3, 2)  # counter-clockwise from outside
    positions = b"".join(struct.pack("<3f", *corner) for corner in corners)
    binary = positions + struct.pack(f"<{len(indices)}H", *indices)
    document = {
        "asset": {"version": "2.0"},
        "scene": 0,
        "scenes": [{"nodes": [0]}],
        "nodes": [{"mesh": 0}],
        "meshes": [{"primitives": [{"attributes": {"POSITION": 0}, "indices": 1, "material": 0}]}],
        "materials": [{"pbrMetallicRoughness": {"baseColorFactor": [value / 255 for value in rgb] + [1.0], "metallicFactor": 0.0}}],
        "accessors": [
            {"bufferView": 0, "componentType": GLTF_FLOAT, "count": len(corners), "type": "VEC3",
             "min": [min(axis) for axis in zip(*corners)], "max": [max(axis) for axis in zip(*corners)]},
            {"bufferView": 1, "componentType": GLTF_UNSIGNED_SHORT, "count": len(indices), "type": "SCALAR"},
        ],
        "bufferViews": [
            {"buffer": 0, "byteOffset": 0, "byteLength": len(positions)},
            {"buffer": 0, "byteOffset": len(positions), "byteLength": len(binary) - len(positions)},
        ],
        "buffers": [{"byteLength": len(binary)}],
    }

    def chunk(kind, data, padding):
        data += padding * (-len(data) % 4)
        return struct.pack("<II", len(data), kind) + data

    body = chunk(GLB_JSON_CHUNK, json.dumps(document, separators=(",", ":")).encode("utf-8"), b" ") + chunk(GLB_BIN_CHUNK, binary, b"\0")
    return struct.pack("<III", GLB_MAGIC, 2, 12 + len(body)) + body


FLAC_RATE = 44100
FLAC_BLOCK = 4096
FAKE_MAX_SECONDS = 0.5


def _crc8(data):
    crc = 0
    for byte in data:
        crc ^= byte
        for _ in range(8):
            crc = ((crc << 1) ^ 0x07) & 0xFF if crc & 0x80 else (crc << 1) & 0xFF
    return crc


def _crc16(data):
    crc = 0
    for byte in data:
        crc ^= byte << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x8005) & 0xFFFF if crc & 0x8000 else (crc << 1) & 0xFFFF
    return crc


def _utf8_number(value):
    """FLAC's frame number coding (UTF-8 extended to 36 bits); a fake sound has few frames."""
    if value < 0x80:
        return bytes([value])
    if value < 0x800:
        return bytes([0xC0 | (value >> 6), 0x80 | (value & 0x3F)])
    return bytes([0xE0 | (value >> 12), 0x80 | ((value >> 6) & 0x3F), 0x80 | (value & 0x3F)])


def tiny_flac(seconds, frequency=440.0, rate=FLAC_RATE):
    """A stereo 16-bit FLAC of a tone (the fake generator's sounds): verbatim subframes, real CRCs, so any decoder reads it."""
    import math

    total = max(1, int(rate * seconds))
    samples = [int(0.3 * 32767 * math.sin(2 * math.pi * frequency * i / rate)) for i in range(total)]
    info = struct.pack(">HH", FLAC_BLOCK, FLAC_BLOCK) + bytes(6)  # the frame sizes: unknown
    # 20 bits rate, 3 bits channels - 1, 5 bits bits - 1, 36 bits total samples
    packed = (rate << 44) | (1 << 41) | (15 << 36) | total
    info += packed.to_bytes(8, "big") + bytes(16)
    out = bytearray(b"fLaC" + bytes([0x80]) + len(info).to_bytes(3, "big") + info)
    for number, start in enumerate(range(0, total, FLAC_BLOCK)):
        block = samples[start:start + FLAC_BLOCK]
        # sync, fixed block size; block size from the 16-bit field, rate and depth from STREAMINFO; independent stereo
        header = bytearray([0xFF, 0xF8, 0x70, 0x10]) + _utf8_number(number) + struct.pack(">H", len(block) - 1)
        header.append(_crc8(header))
        frame = bytearray(header)
        for divisor in (1, 2):  # the right channel is the left at half level: in phase, so a mix to mono keeps it
            frame.append(0x02)  # verbatim subframe, no wasted bits
            frame += b"".join(struct.pack(">h", s // divisor) for s in block)
        frame += struct.pack(">H", _crc16(frame))
        out += frame
    return bytes(out)


def flac_info(data):
    """(sample rate, channels, seconds) of a FLAC's STREAMINFO, or None when the bytes are not FLAC."""
    if len(data) < 42 or data[:4] != b"fLaC" or data[4] & 0x7F != 0:
        return None
    packed = int.from_bytes(data[18:26], "big")
    rate = packed >> 44
    channels = ((packed >> 41) & 0x7) + 1
    total = packed & ((1 << 36) - 1)
    return rate, channels, (total / rate if rate else 0.0)


class FakeSession(Session):
    def __init__(self, generator, job, plan):
        self.generator = generator
        self.job = job
        self.plan = plan  # the artgen_comfyui.ComfyUIPlan of a ComfyUI job, else None

    def start(self, status):
        self.generator.jobs.append(self.job)

    def run(self, seed, on_progress=None, cancel=None):
        images = self.generator.render(self.job, seed, on_progress, cancel)
        return Output(images, self.plan.provenance(self.plan.graph(seed)) if self.plan else {})


class FakeGenerator(Generator):
    """Stands for any provider: records the jobs and the seeds and answers each seed with a small PNG whose colour follows it, a
    short FLAC tone for a sound or a tiny .glb of that colour for a model; `state` and `fail` steer it. A ComfyUI job is checked and
    recorded in the provenance as ComfyUI would."""

    name = "fake"

    def serves(self, provider):
        return True

    def __init__(self, steps=3, state=GeneratorState.READY, fail=None):
        self.steps = steps
        self.state = state
        self.fail = fail
        self.jobs = []  # of every session that started
        self.seeds = []  # of every image asked for

    def status(self):
        details = {"kinds": ["audio", "image", "model", "structure", "style"]}
        return GeneratorStatus(self.state, "" if self.state == GeneratorState.READY else f"fake: {self.state}", details)

    def info(self):
        return {"name": self.name, "version": "1"}

    def choices(self):
        return {
            "CheckpointLoaderSimple": {"ckpt_name": ["sd_xl_base_1.0.safetensors", "fake_model.safetensors"]},
            "VAELoader": {"vae_name": ["sdxl.vae.safetensors"]},
            "KSampler": {"sampler_name": ["euler", "dpmpp_2m"], "scheduler": ["normal", "karras"]},
            "LoadBackgroundRemovalModel": {"bg_removal_name": ["birefnet.safetensors"]},
        }

    def open(self, job):
        import artgen_comfyui  # it builds on this module

        return FakeSession(self, job, artgen_comfyui.ComfyUIPlan(job) if isinstance(job.settings, artgen_comfyui.Workflow) else None)

    def render(self, job, seed, on_progress=None, cancel=None):
        """The files of one seed; a test's fake overrides it."""
        self.seeds.append(seed)
        for step in range(1, self.steps + 1):
            if cancel is not None and cancel.is_set():
                raise Cancelled()
            if on_progress:
                on_progress(step, self.steps)
        if self.fail:
            raise GenerationError(self.fail)
        if job.kind == artgen_preset.KIND_AUDIO:
            seconds = job.params.get(artgen_preset.DURATION_INPUT, FAKE_MAX_SECONDS)
            return [Image(tiny_flac(min(float(seconds), FAKE_MAX_SECONDS), 220.0 + seed % 440), f"fake_{seed}.flac")]
        rgb = (seed % 256, (seed // 256) % 256, 128)
        if job.kind == artgen_preset.KIND_MODEL:
            return [Image(tiny_glb(rgb), f"fake_{seed}.glb")]
        return [Image(tiny_png(8, 8, rgb), f"fake_{seed}.png")]
