"""The agent's art tools over the editor's art session (tools/agentchat/CLAUDE.md, "The agent's tools").

Each function takes `call(method, params)`, the control call of the tool server, so it is tested without a server or an editor and imports no
`mcp`. They go through the editor's session (`artgen_state`, `artgen_generate`, `artgen_accept`), as the skill /artgen does, so a run is the one
the Generate panel shows and `artgen_accept` can use. Every rule that keeps money from being spent fails closed: what the editor's list does not
show as free, a preset that is not a named image preset, or an answer of an unexpected shape is a refusal that sends nothing.
"""

import re
import time
from typing import Any, Callable

from bagi_control_client import ControlError

Call = Callable[[str, dict[str, Any]], Any]

MIN_COUNT = 1
MAX_COUNT = 4
MAX_SUBJECT_CHARS = 500
# The longest `generate_status` holds the tool server's one control connection (every other tool waits, so the model's turn), and how often it looks again
MAX_WAIT_SECONDS = 20
POLL_SECONDS = 1.0
SPRITE_NAME = re.compile(r"[A-Za-z0-9_-]{1,64}")
# A preset row that names no provider is the local generator's (src/Widgets/ArtGen/Provider/CLAUDE.md)
DEFAULT_PROVIDER = "comfyui"
KIND_IMAGE = "image"
KIND_AUDIO = "audio"
RUN_ACTIVE = ("Queued", "Running")
RUN_DONE = "Done"
LIBRARY_DOCUMENT = "library:sprites"
ACCEPT_KEYS = ("sprite", "texturePath", "width", "height")
VARIANT_KEYS = ("seed", "path", "kind")
RUN_KEYS = ("id", "state", "preset", "subject", "count", "image", "step", "steps", "error")


class ToolRefused(Exception):
    """A rule of the chat's art tools says no; the message says why and what to do instead. Nothing was sent to the editor."""


def _integer(value: Any) -> bool:
    return isinstance(value, int) and not isinstance(value, bool)


def _state(call: Call) -> tuple[dict[str, Any], dict[str, Any]]:
    answer = call("artgen_state", {})
    service = answer.get("service") if isinstance(answer, dict) else None
    if not isinstance(service, dict):
        raise ToolRefused("the editor's art session gave no state; is the Generate panel part of this editor?")
    run = answer.get("run")
    return service, run if isinstance(run, dict) else {}


def _variants(run: dict[str, Any]) -> list[dict[str, Any]]:
    """The run's variants; a run with none says nothing, one whose `variants` is not a list is a refusal rather than a crash on a malformed answer."""
    variants = run.get("variants", [])
    if not isinstance(variants, list):
        raise ToolRefused("the editor's art session gave a run whose variants are not a list")
    return [variant for variant in variants if isinstance(variant, dict)]


def _rows(service: dict[str, Any], key: str) -> list[dict[str, Any]]:
    rows = service.get(key)
    return [row for row in rows if isinstance(row, dict)] if isinstance(rows, list) else []


def is_free(preset: dict[str, Any], service: dict[str, Any]) -> bool:
    """A preset is free when neither its row nor its provider's says a price or a spend. A provider the list does not describe is not free."""
    if preset.get("price") is not None:
        return False
    provider_name = preset.get("provider") or DEFAULT_PROVIDER
    provider = next((row for row in _rows(service, "providers") if row.get("name") == provider_name), None)
    if provider is None:
        return False
    return provider.get("price") is None and provider.get("spend") is None


def _usable_names(service: dict[str, Any]) -> list[str]:
    return sorted(
        str(row.get("name"))
        for row in _rows(service, "presets")
        if row.get("kind") == KIND_IMAGE and not row.get("error") and is_free(row, service)
    )


def generate_image(call: Call, preset: str, subject: str, count: int = MAX_COUNT, seed: int | None = None) -> dict[str, Any]:
    """Starts a run of a named, free image preset; the editor answers at once and `generate_status` follows the run."""
    if not isinstance(preset, str) or not preset:
        raise ToolRefused("preset must be the name of an image preset of generate_status")
    if not isinstance(subject, str) or not subject.strip():
        raise ToolRefused("subject must say what to draw")
    if len(subject) > MAX_SUBJECT_CHARS:
        raise ToolRefused(f"subject is {len(subject)} characters, the most is {MAX_SUBJECT_CHARS}")
    if not _integer(count) or not MIN_COUNT <= count <= MAX_COUNT:
        raise ToolRefused(f"count must be a whole number from {MIN_COUNT} to {MAX_COUNT}")
    if seed is not None and not _integer(seed):
        raise ToolRefused("seed must be a whole number or left out")
    service, _run = _state(call)
    if not service.get("connected"):
        raise ToolRefused("the art service is not connected: the person starts it in the Generate panel (Start the service), then try again")
    row = next((row for row in _rows(service, "presets") if row.get("name") == preset), None)
    if row is None:
        raise ToolRefused(f"no preset named '{preset}'; the free image presets are: {', '.join(_usable_names(service)) or 'none'}")
    if row.get("kind") != KIND_IMAGE:
        raise ToolRefused(f"preset '{preset}' makes {row.get('kind') or 'something else'}, not images; this chat makes images only")
    if row.get("error"):
        raise ToolRefused(f"preset '{preset}' is broken ({row['error']}); use another one or ask the person to fix it")
    if not is_free(row, service):
        raise ToolRefused(f"preset '{preset}' is paid or its provider is not known to be free; the person generates it in the Generate panel")
    params: dict[str, Any] = {"preset": preset, "subject": subject.strip(), "count": count}
    if seed is not None:
        params["seed"] = seed
    return {"started": True, "run": call("artgen_generate", params)}


def _status(call: Call) -> dict[str, Any]:
    service, run = _state(call)
    presets = [{"name": row.get("name"), "kind": row.get("kind"), "free": is_free(row, service) and not row.get("error")} for row in _rows(service, "presets")]
    answer: dict[str, Any] = {
        "service": {key: service.get(key) for key in ("connected", "state", "reason")},
        "presets": presets,
        "run": None,
    }
    if run:
        shown = {key: run.get(key) for key in RUN_KEYS}
        shown["variants"] = [{key: variant.get(key) for key in VARIANT_KEYS} for variant in _variants(run)]
        answer["run"] = shown
    return answer


def generate_status(
    call: Call, wait_seconds: float = 0, clock: Callable[[], float] = time.monotonic, sleep: Callable[[float], None] = time.sleep
) -> dict[str, Any]:
    """The service, the presets and the run; with `wait_seconds` it looks again every second while the run is queued or running."""
    if isinstance(wait_seconds, bool) or not isinstance(wait_seconds, (int, float)) or wait_seconds < 0:
        raise ToolRefused("wait_seconds must be a number of seconds, 0 or more")
    deadline = clock() + min(wait_seconds, MAX_WAIT_SECONDS)
    answer = _status(call)
    while answer["run"] is not None and answer["run"]["state"] in RUN_ACTIVE and clock() < deadline:
        sleep(POLL_SECONDS)
        answer = _status(call)
    return answer


def _library_names(call: Call) -> set[str] | None:
    """The names of the sprite library, or None when they cannot be read (no library document: the check is then left to the editor)."""
    try:
        answer = call("doc_snapshot", {"document": LIBRARY_DOCUMENT})
    except ControlError:
        return None
    pending = [answer]
    while pending:
        item = pending.pop()
        if isinstance(item, dict):
            sprites = item.get("sprites")
            if isinstance(sprites, list):
                return {sprite["name"] for sprite in sprites if isinstance(sprite, dict) and isinstance(sprite.get("name"), str)}
            pending.extend(item.values())
    return None


def accept_image(call: Call, seed: int, sprite: str, replace: bool = False) -> dict[str, Any]:
    """Takes a variant of the finished run into the game as the sprite `sprite`. It never uses the sprite on a node and never changes how the image is processed."""
    if not _integer(seed):
        raise ToolRefused("seed must be the whole number of a variant of the run")
    if not isinstance(sprite, str) or not SPRITE_NAME.fullmatch(sprite):
        raise ToolRefused("sprite must be 1 to 64 characters of A-Z a-z 0-9 _ -")
    _service, run = _state(call)
    if run.get("state") != RUN_DONE:
        raise ToolRefused(f"there is no finished run to accept from (the run is {run.get('state') or 'none'}); wait with generate_status")
    variants = _variants(run)
    variant = next((variant for variant in variants if variant.get("seed") == seed), None)
    if variant is None:
        raise ToolRefused(f"the run has no variant with seed {seed}; its seeds are: {', '.join(str(v.get('seed')) for v in variants) or 'none'}")
    if variant.get("kind", KIND_IMAGE) != KIND_IMAGE:
        raise ToolRefused("this variant is a sound; this chat accepts images only")
    names = _library_names(call)
    if names is not None and sprite in names and replace is not True:
        raise ToolRefused(f"the sprite library already has '{sprite}'; pick another name, or pass replace=true to replace it")
    answer = call("artgen_accept", {"seed": seed, "sprite": sprite})
    return {key: answer[key] for key in ACCEPT_KEYS if isinstance(answer, dict) and key in answer}
