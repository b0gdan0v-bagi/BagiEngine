"""
The generation service (tools/artgen/CLAUDE.md, "The service"): a request of a preset, a subject, a count and a seed becomes
that many images on disk, each with its provenance file. The editor bridge and the MCP tool call `generate()`; they never talk
to a generator themselves. What a job becomes on a generator is the provider's (artgen_generators.py).
"""

import json
import random
import re
from dataclasses import dataclass
from datetime import datetime, timezone
from pathlib import Path

import artgen_blender
import artgen_checks
import artgen_model
import artgen_preset
import artgen_providers
import artgen_reference
import artgen_spend
from artgen_generators import Cancelled, GenerationError, GeneratorState, Job, JobReference, RequestError, flac_info

PROVENANCE_FORMAT = 1
PROVENANCE_SUFFIX = ".artgen.json"
# ComfyUI takes a seed up to 2**64 - 1; 2**32 keeps the numbers short enough to read and type back.
SEED_RANGE = 2**32
MAX_COUNT = 16
# What of a verdict the progress event carries (the metrics and the thresholds are in the provenance file)
EVENT_CHECK_KEYS = ("passed", "failed", "error")
# The editor reads seeds as int64
SEED_LIMIT = 2**63
# How far past the base seeds an extra image looks for a seed whose file is not there yet
MAX_SEED_PROBES = 1000
# What a file of each kind is called when the generator's own name has no extension
DEFAULT_SUFFIXES = {artgen_preset.KIND_IMAGE: ".png", artgen_preset.KIND_AUDIO: ".flac", artgen_preset.KIND_MODEL: artgen_model.MODEL_SUFFIX}
OUTPUT_SUFFIXES = tuple(DEFAULT_SUFFIXES.values())
# The generator's own file of a model that is cleaned, kept beside the cleaned one (`<stem>_<seed>.raw.glb`)
RAW_SUFFIX = ".raw" + artgen_model.MODEL_SUFFIX
# The name of the check in a variant's `failed` when its cleanup failed
CLEANUP_CHECK_NAME = "cleanup"


@dataclass
class Request:
    preset: object  # artgen_preset.Preset
    subject: str
    count: int = 4
    seed: int | None = None  # None: a random one; image i takes seed + i
    out_dir: Path = Path(".")
    name: str = ""  # the file name stem; the subject's slug by default
    reference: dict | None = None  # a `reference` as artgen_reference.py reads it: replaces the preset's own whole
    app_root: Path | None = None  # what a relative reference image is read from
    # Regeneration: more images on the next seeds while fewer than `min_pass` of them pass their checks. None takes the preset's
    # `regenerate` (artgen_preset.py), else `count` and no extra images.
    min_pass: int | None = None
    extra: int | None = None
    max_cost: float | None = None  # USD this run may spend on a paid provider; can only lower the limit of a run (artgen_spend.py)
    engine_program: str | Path | None = None  # judges the files of a model preset (artgen_model.py); None: no verdict
    blender_program: str | Path | None = None  # cleans the files of a model preset with a `cleanup` (artgen_blender.py)
    app: str = ""  # the project the files are for, when the checkout that makes them is not it


@dataclass
class Result:
    path: Path
    provenance_path: Path
    seed: int
    provenance: dict
    extra: bool = False  # made after the `count` images because too few passed


def slug(text, fallback="image"):
    value = re.sub(r"[^a-z0-9]+", "_", text.lower()).strip("_")
    return value[:48] or fallback


def check_request(request):
    if not 1 <= request.count <= MAX_COUNT:
        raise RequestError(f"count must be 1 to {MAX_COUNT}, not {request.count}")
    if request.seed is not None and not 0 <= request.seed < 2**63:
        raise RequestError("seed must be a non-negative integer below 2**63")
    if request.max_cost is not None and not artgen_spend.is_amount(request.max_cost):
        raise RequestError(f"max_cost must be a number of USD, 0 or more, not {request.max_cost!r}")
    for name, value in (("min_pass", request.min_pass), ("extra", request.extra)):
        if value is not None and type(value) is not int:
            raise RequestError(f"{name} must be an integer, not {value!r}")
    if request.min_pass is not None and not 1 <= request.min_pass <= request.count:
        raise RequestError(f"min_pass must be 1 to the count ({request.count}), not {request.min_pass}")
    if request.extra is not None and not 0 <= request.extra <= artgen_preset.MAX_EXTRA:
        raise RequestError(f"extra must be 0 to {artgen_preset.MAX_EXTRA}, not {request.extra}")
    if request.preset.cleanup is not None and not request.blender_program:
        raise RequestError(
            f"the preset '{request.preset.name}' asks for a cleanup in Blender and none is found: "
            f"pass --blender or set \"{artgen_blender.BLENDER_SETTING}\" in tools/artgen/local.json"
        )
    lods = (request.preset.cleanup or {}).get("lods")
    if lods is not None and artgen_model.asks_for_levels(lods) and not request.engine_program:
        raise RequestError(
            f"the preset '{request.preset.name}' asks for levels of detail and there is no engine program to make them: "
            f"pass --engine or set \"{artgen_model.ENGINE_SETTING}\" in tools/artgen/local.json"
        )
    if request.extra:
        if request.preset.kind == artgen_preset.KIND_MODEL:
            raise RequestError("extra is for an image: a model is not made again when its check fails")
        if request.preset.kind != artgen_preset.KIND_IMAGE:
            raise RequestError("extra is for an image: a sound has no checks that could fail")
        if request.preset.checks is None:
            raise RequestError(f"extra needs the checks of the preset, and its \"{artgen_preset.CHECKS_KEY}\" is false")


def regeneration_of(request):
    """(min_pass, extra) a checked request runs with: its own keys, else the preset's `regenerate`, else the count and nothing extra.
    A preset's `minPass` above the count is the count."""
    rule = request.preset.regenerate or {}
    extra = request.extra if request.extra is not None else rule.get("extra", 0)
    min_pass = request.min_pass if request.min_pass is not None else min(rule.get("minPass") or request.count, request.count)
    return min_pass, extra


def is_failing(result):
    """Only a verdict of `passed: false` fails: a picture without alpha has none and one that cannot be read has `null`, and another
    image cannot cure either."""
    return result.provenance.get("checks", {}).get("passed") is False


def count_passing(results):
    return sum(1 for result in results if not is_failing(result))


def record_beside(file):
    """The provenance record to read beside the content file `file`: `<file name>.artgen.json`, which an accept of the editor
    writes into an app, else `<stem>.artgen.json`, which the art pipeline writes and an older editor wrote."""
    file = Path(file)
    named = file.with_name(file.name + PROVENANCE_SUFFIX)
    return named if named.is_file() else file.with_name(file.stem + PROVENANCE_SUFFIX)


def free_seed(out_dir, stem, start):
    """The first seed from `start` up whose file `<stem>_<seed>` (picture, sound or provenance) is not in `out_dir`, or None when
    none is free in MAX_SEED_PROBES seeds or before SEED_LIMIT. A file already there is never written over: an earlier run's
    image, or a variant the editor's more-run drew its own seeds for."""
    for seed in range(start, min(start + MAX_SEED_PROBES, SEED_LIMIT)):
        names = [f"{stem}_{seed}{suffix}" for suffix in OUTPUT_SUFFIXES + (RAW_SUFFIX,)] + [f"{stem}_{seed}{PROVENANCE_SUFFIX}"]
        if not any((Path(out_dir) / name).exists() for name in names):
            return seed
    return None


def prepare_reference(request):
    """The reference of a request as (reference, pictures of the job): (None, ()) without one. Everything that can be wrong with its
    shape and its pictures is found here, from the files only, before the generator is asked anything and before anything is
    written."""
    reference = artgen_reference.reference_of(request.preset, request.reference)
    if reference is None:
        return None, ()
    # Who named the pictures decides where they may be read from: the request's is an act of its sender, the preset's is content
    preset = request.preset if request.reference is None else None
    try:
        resolved = [artgen_reference.resolve_image(request.app_root, image, preset) for image in artgen_reference.images_of(reference)]
    except artgen_reference.ReferenceImageError as error:
        raise RequestError(str(error)) from error
    mode, weight = reference["mode"], reference["weight"]
    return reference, tuple(JobReference(picture.data, picture.sha256, picture.extension, mode, weight) for picture in resolved)


def clean_variant(request, raw_bytes, raw_path, path):
    """Writes the generator's model as `raw_path`, cleans it into `path` (artgen_blender.py) and has the engine make its levels of
    detail there (artgen_model.py); the `cleanup` record of the provenance: {"ok", the script's report or "error", "lods",
    "raw": {file, bytes, sha256}}. A cleanup that fails is data, not an error of the run: the raw bytes are written as the variant
    itself, so what was waited or paid for is kept. So are failing levels: the variant stays without them."""
    raw_path.write_bytes(raw_bytes)
    raw = artgen_blender.raw_record(raw_path.name, raw_bytes)
    answer = artgen_blender.clean_model(request.blender_program, raw_path, path, triangles=request.preset.cleanup.get("triangles"),
                                        collision_parts=request.preset.cleanup.get("collisionParts"))
    if not answer["ok"]:
        path.write_bytes(raw_bytes)
        return {"ok": False, "error": answer["error"], "raw": raw}
    record = {**answer["report"], "raw": raw}
    lods = artgen_model.cleanup_lods(request.engine_program, path, request.preset.cleanup.get("lods"))
    if lods is not None:
        record["lods"] = lods
    return record


def job_of(preset, subject, references=(), file_prefix="artgen"):
    """The provider-neutral job of a preset and a subject."""
    return Job(
        kind=preset.kind,
        prompt=artgen_preset.final_prompt(preset, subject),
        negative=preset.negative,
        size=(preset.width, preset.height) if preset.width else None,
        params=dict(preset.params),
        references=tuple(references),
        file_prefix=file_prefix,
        settings=preset.settings,
    )


def provenance_of(request, job, seed, output, generator_info, now=None, reference=None, cost=None, file=None, cleanup=None):
    """The record of the first image of `output`. `reference` is the checked reference of the run (prepare_reference), `cost` what a
    paid provider is charged for it, `file` where the image was written, `cleanup` the record of clean_variant."""
    preset = request.preset
    capabilities = artgen_providers.spec_of(preset.provider, preset.name).capabilities
    image = output.images[0]
    provider = dict(output.provenance)
    provider_reference = provider.pop("reference", {})
    record = {
        "provenance": PROVENANCE_FORMAT,
        "preset": preset.name,
        "presetSource": preset.source,
        "presetHash": preset.file_hash,
        "presetData": preset.data,
        "provider": preset.provider,
        "kind": preset.kind,
        "subject": request.subject,
        "prompt": job.prompt,
        "negative": preset.negative,
        "seed": seed,
        "seedReproduces": capabilities.seed_reproduces,
        "size": [preset.width, preset.height] if preset.width else None,
        "params": preset.params,
        **provider,
        "generator": generator_info,
        "generatorFile": image.name,
        "date": (now or datetime.now(timezone.utc)).isoformat(timespec="seconds"),
    }
    if request.name:
        record["name"] = request.name
    if request.app:
        record["app"] = request.app
    if cost is not None:
        record["cost"] = artgen_spend.cost_record(cost)
    if reference:
        record["reference"] = {
            "mode": reference["mode"],
            "image": reference["image"],
            "hash": job.references[0].sha256,
            "weight": reference["weight"],
            **provider_reference,
        }
        more = reference.get(artgen_reference.MORE_IMAGES_KEY)
        if more:
            record["reference"][artgen_reference.MORE_IMAGES_KEY] = [
                {"image": image, "hash": picture.sha256} for image, picture in zip(more, job.references[1:])
            ]
    if preset.kind == artgen_preset.KIND_AUDIO:
        # The asked length and what the file holds (FLAC: read from its STREAMINFO)
        record["duration"] = preset.duration
        info = flac_info(image.data)
        record["sampleRate"], record["channels"], record["seconds"] = info if info else (None, None, None)
    elif preset.kind == artgen_preset.KIND_MODEL:
        # The engine judges the written file (the cleaned one); without a program there is no verdict and no key. A model whose
        # cleanup failed is judged by that alone: its raw file is no variant to take
        if cleanup is not None:
            record["cleanup"] = cleanup
        if cleanup is not None and not cleanup["ok"]:
            record["checks"] = {"passed": False, "failed": [CLEANUP_CHECK_NAME], "error": cleanup["error"]}
        elif request.engine_program and file:
            record["checks"] = artgen_model.check_model(request.engine_program, file)
    elif preset.checks is not None:
        # No alpha channel (an icon) gives no verdict and no key; a picture that cannot be read is a verdict with an error, never a failed run
        verdict = artgen_checks.check_png(image.data, preset.checks)
        if verdict is not None:
            record["checks"] = verdict
    return record


def budget_of(request, session, ledger=None):
    """The artgen_spend.Budget of a run on a paid session, None for a free one."""
    estimate = session.estimate()
    if estimate is None:
        return None
    return artgen_spend.Budget(ledger or artgen_spend.Ledger(), artgen_spend.load_limits(), estimate, request.max_cost)


def generate(request, generator, on_progress=None, cancel=None, rng=random, ledger=None, on_error=None):
    """Runs the images one by one and writes each as soon as it is there, so a cancel keeps what was done.

    `on_progress(event)` gets dicts: {"kind": "step", "image": i, "count": n, "step": s, "steps": m, "seed": seed} while an
    image (or a sound, or a model) runs and {"kind": "image", "image": i, "count": n, "seed": seed, "path": str, "output": the
    preset's kind} when it is written, with "checks": {"passed", "failed"} (or "error") when the variant has a verdict. After the `count` images, while
    fewer than `min_pass` of them are not failing and fewer than `extra` extra images were made, one more is made on the next free
    seed (artgen_service.free_seed); its events say "extra": true and a `count` of the images planned so far. Short at the limit is
    not an error: the verdicts are in the provenance. Returns the results; `Cancelled` and `GenerationError` of the generator pass
    through after the images done so far are written.

    A paid session (`estimate()` not None) spends within artgen_spend.Budget over `ledger` (the machine's by default). A `count`
    that cannot be paid is refused before anything is written. {"kind": "estimate", "perImage", "count", "maxExtra", "total"} goes
    out before the first call and {"kind": "spent", "amount"} at the end, however the run ends. An extra that no longer fits is not
    made: {"kind": "budget", "reason"}; a base image that no longer fits raises artgen_spend.OverBudget. A cancel waits for the call
    in flight, whose file is written, and raises `Cancelled` then.

    `on_error(seed, attempt, error)` is asked about a GenerationError of a free session (`attempt` from 1 for that seed): True makes
    the seed again, False leaves its picture out and goes on, a raise ends the run. A paid call is never made again by itself.
    """
    check_request(request)
    if not generator.serves(request.preset.provider):
        raise RequestError(
            f"the preset '{request.preset.name}' is for the provider '{request.preset.provider}', not for the generator '{generator.name}'"
        )
    reference, pictures = prepare_reference(request)
    stem = request.name or slug(request.subject)
    job = job_of(request.preset, request.subject, pictures, f"artgen_{stem}")
    session = generator.open(job)
    status = generator.status()
    if status.state != GeneratorState.READY:
        raise RequestError(f"the generator is {status.state}: {status.reason}")
    budget = budget_of(request, session, ledger)
    min_pass, extra_limit = regeneration_of(request)
    results = []

    def tell(event):
        if on_progress:
            on_progress(event)

    def stop_if_cancelled():
        """A paid session does not see the cancel, so it takes effect between the calls."""
        if cancel is not None and cancel.is_set():
            raise Cancelled()

    def run_seed(seed, step):
        """The Output of `seed`, None when `on_error` leaves the picture out."""
        attempt = 1
        while True:
            try:
                return session.run(seed, on_progress=step, cancel=None if budget else cancel)
            except GenerationError as error:
                if budget or on_error is None:
                    raise
                if not on_error(seed, attempt, error):
                    return None
                attempt += 1

    def make_image(seed, count, extra):
        """`count` is what the events say the run holds so far: the request's for a base image, the images planned up to this one
        for an extra, so the editor's label never reads past its total."""
        index = len(results)
        flag = {"extra": True} if extra else {}

        def step(value, steps):
            tell({"kind": "step", "image": index, "count": count, "step": value, "steps": steps, "seed": seed, **flag})

        if budget:
            stop_if_cancelled()
            reservation = budget.reserve()
        try:
            output = run_seed(seed, step)
        except BaseException as error:  # Ctrl+C too: the reservation must be closed by what is known of the call
            if budget:
                budget.fail(reservation, error)
            raise
        if output is None:
            return
        cost = budget.charged(output.cost) if budget else None
        try:
            image = output.images[0]
            suffix = Path(image.name).suffix.lower() or DEFAULT_SUFFIXES[request.preset.kind]
            path = out_dir / f"{stem}_{seed}{suffix}"
            cleanup = None
            if request.preset.cleanup is not None:
                cleanup = clean_variant(request, image.data, path.with_name(f"{stem}_{seed}{RAW_SUFFIX}"), path)
            else:
                path.write_bytes(image.data)
            provenance = provenance_of(request, job, seed, output, info, reference=reference, cost=cost, file=path, cleanup=cleanup)
            provenance_path = path.with_name(path.stem + PROVENANCE_SUFFIX)
            provenance_path.write_text(json.dumps(provenance, indent=2) + "\n", encoding="utf-8")
            results.append(Result(path, provenance_path, seed, provenance, extra))
            event = {"kind": "image", "image": index, "count": count, "seed": seed, "path": str(path), "output": request.preset.kind, **flag}
            if "checks" in provenance:
                event["checks"] = {key: provenance["checks"][key] for key in EVENT_CHECK_KEYS if key in provenance["checks"]}
            tell(event)
        finally:  # after the file: what was paid for is kept even when the ledger cannot be written now
            if budget:
                budget.settle(reservation, cost)
        if budget:
            stop_if_cancelled()

    if budget:
        budget.check(request.count)
        tell(budget.estimate_event(request.count, extra_limit))
    try:
        session.start(status)
        first_seed = request.seed if request.seed is not None else rng.randrange(SEED_RANGE)
        out_dir = Path(request.out_dir)
        out_dir.mkdir(parents=True, exist_ok=True)
        info = generator.info()
        for index in range(request.count):
            make_image(first_seed + index, request.count, False)
        next_seed = first_seed + request.count
        # One image at a time, so the run ends at the first one that makes enough pass
        for _ in range(extra_limit):
            if count_passing(results) >= min_pass:
                break
            seed = free_seed(out_dir, stem, next_seed)
            if seed is None:
                break
            try:
                make_image(seed, len(results) + 1, True)
            except artgen_spend.OverBudget as error:
                tell({"kind": artgen_spend.BUDGET_EVENT, "reason": str(error)})
                break
            next_seed = seed + 1
    finally:
        if budget:
            tell(budget.spent_event())
    return results
