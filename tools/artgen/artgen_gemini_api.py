"""
The client of the Gemini API (tools/artgen/gemini/CLAUDE.md, "The API client"): the key, the probe of key and model, one
interaction that makes a picture, and the generator state the two show. What the API is (the model, paths, error codes) is data
of gemini/model.json. The key goes into one header and nowhere else: every text that leaves this module is scrubbed of it.
Standard library only.
"""

import base64
import hashlib
import http.client
import json
import os
import re
import threading
import time
import urllib.error
import urllib.parse
import urllib.request
from dataclasses import dataclass, field
from http import HTTPStatus
from pathlib import Path

import comfyui_check
from artgen_generators import GenerationError, GeneratorState, GeneratorStatus

FACTS = json.loads((Path(__file__).resolve().parent / "gemini" / "model.json").read_text(encoding="utf-8"))
KEY_VARIABLE = "GEMINI_API_KEY"
KEY_SETTING = "geminiApiKey"  # of tools/artgen/local.json
KEY_HEADER = "x-goog-api-key"
REVISION_HEADER = "Api-Revision"
# What a key is made of: anything else cannot go into a header, and the HTTP library would quote it in its refusal
KEY_PATTERN = re.compile(r"[!-~]+")
HIDDEN = "<key>"
LOOPBACK_HOSTS = ("127.0.0.1", "localhost", "::1")
# Both are of one wait on the socket: a picture is minutes of silence, a probe is asked while a person waits
CREATE_TIMEOUT_S = 300.0
PROBE_TIMEOUT_S = 2.0
# How long an answer of the probe is believed: a good one for long, a bad one briefly, as the user is repairing it
READY_CACHE_S = 300.0
FAILED_CACHE_S = 60.0
# How long a quota or billing refusal of a run stays the status: the probe is free and cannot see either
HOLD_S = 60.0
MAX_ANSWER_BYTES = 64 * 1024 * 1024
MAX_ERROR_BYTES = 64 * 1024
MAX_MESSAGE_CHARS = 500


class GeminiError(GenerationError):
    """A request that gave no answer to use. `billed` says whether it can have been billed (artgen_generators.GenerationError),
    `state` is the generator state it shows, `code` the API's error code ("" when the API gave none)."""

    def __init__(self, message, state=GeneratorState.OFFLINE, billed=True, code=""):
        super().__init__(message, billed=billed)
        self.state = state
        self.code = code


@dataclass(frozen=True)
class InlineImage:
    mime_type: str
    data: bytes  # empty when what came is not base64


@dataclass(frozen=True)
class Interaction:
    """The answer to a create, as far as it is understood: what is missing or of another type is empty."""

    id: str = ""
    model: str = ""
    status: str = ""  # the API's: "completed", "incomplete", "failed", ...
    images: tuple = ()  # of InlineImage, the model's output only
    text: str = ""
    usage: dict = field(default_factory=dict)  # as the API counted it
    error_code: str = ""
    error_message: str = ""


def read_key():
    """(key, "") or ("", why there is none): `GEMINI_API_KEY`, else `geminiApiKey` of local.json. The reason quotes no value."""
    path = Path(comfyui_check.LOCAL_SETTINGS)
    key, source = os.environ.get(KEY_VARIABLE, "").strip(), KEY_VARIABLE
    if not key:
        source = f"\"{KEY_SETTING}\" of {path}"
        try:
            settings = json.loads(path.read_text(encoding="utf-8"))
        except FileNotFoundError:
            settings = {}
        except (OSError, ValueError):
            return "", f"no API key: {KEY_VARIABLE} is not set and {path} cannot be read"
        value = settings.get(KEY_SETTING, "") if isinstance(settings, dict) else None
        if not isinstance(value, str):
            return "", f"no API key: {source} is not text"
        key = value.strip()
    if not key:
        return "", f"no API key: set {KEY_VARIABLE}, or \"{KEY_SETTING}\" in {path}"
    if not KEY_PATTERN.fullmatch(key):
        return "", f"no API key: {source} holds characters a key cannot have"
    return key, ""


def _dict(value):
    return value if isinstance(value, dict) else {}


def _list(value):
    return value if isinstance(value, list) else []


def _text(value):
    return value if isinstance(value, str) else ""


def _json_object(payload, key):
    """The JSON object of an answer, None when it is none. The key is hidden in the parsed strings too: an echo of it may be escaped,
    which a scrub of the bytes does not see."""
    try:
        value = _scrubbed(json.loads(payload), key)
    except (ValueError, RecursionError):
        return None
    return value if isinstance(value, dict) else None


def _decoded(data):
    try:
        return base64.b64decode(data, validate=True)
    except (TypeError, ValueError):
        return b""


def parse_interaction(answer):
    images, texts, errors = [], [], [answer.get("error")]
    for step in map(_dict, _list(answer.get("steps"))):
        errors.append(step.get("error"))
        if step.get("type") != "model_output":
            continue
        for part in map(_dict, _list(step.get("content"))):
            if part.get("type") == "text":
                texts.append(_text(part.get("text")))
            elif part.get("type") == "image":
                images.append(InlineImage(_text(part.get("mime_type")), _decoded(part.get("data"))))
    error = next((found for found in errors if isinstance(found, dict)), {})
    return Interaction(
        id=_text(answer.get("id")),
        model=_text(answer.get("model")),
        status=_text(answer.get("status")),
        images=tuple(images),
        text="\n".join(text for text in texts if text),
        usage=_dict(answer.get("usage")),
        error_code=str(error.get("code") or ""),
        error_message=_text(error.get("message")),
    )


def _scrubbed(value, key):
    """`value` with the key hidden in every string of it, the names of an object's members included."""
    if isinstance(value, str):
        return value.replace(key, HIDDEN)
    if isinstance(value, list):
        return [_scrubbed(item, key) for item in value]
    if isinstance(value, dict):
        return {_scrubbed(name, key): _scrubbed(item, key) for name, item in value.items()}
    return value


def _state_of(http_status, code, message):
    """The generator state a refusal shows."""
    codes = FACTS["errors"]
    if code in codes["noKey"] or http_status in (HTTPStatus.UNAUTHORIZED, HTTPStatus.FORBIDDEN):
        return GeneratorState.NO_KEY
    named = code in codes["billingWhenNamed"] and "billing" in message.lower()
    if code in codes["billing"] or http_status == HTTPStatus.PAYMENT_REQUIRED or named:
        return GeneratorState.BILLING
    if code in codes["quota"] or http_status == HTTPStatus.TOO_MANY_REQUESTS:
        return GeneratorState.QUOTA
    return GeneratorState.OFFLINE


def _code_of_status(http_status):
    """The API's code for an answer that names none: the HTTP status in snake_case."""
    try:
        return HTTPStatus(http_status).name.lower()
    except ValueError:
        return f"http_{http_status}"


def _refusal(error, key):
    """The GeminiError of an answer with another status than success. A 4xx or 5xx was not billed."""
    try:
        payload = error.read(MAX_ERROR_BYTES)
    except (OSError, http.client.HTTPException):
        payload = b""
    finally:
        error.close()
    if error.code < HTTPStatus.BAD_REQUEST:
        return GeminiError(f"Gemini answered with HTTP {error.code}, a redirect that is not followed: the key goes to one address only; "
                           "the request may have been billed")
    answer = _json_object(payload.replace(key.encode("ascii"), HIDDEN.encode("ascii")), key)
    found = _dict(_dict(answer).get("error"))
    # "status" is where the older answers of Google's APIs name the code, beside a numeric "code"
    named = next((value for value in (found.get("code"), found.get("status")) if isinstance(value, str) and value), "")
    code = named.lower()[:MAX_MESSAGE_CHARS] or _code_of_status(error.code)
    message = (_text(found.get("message")) or _scrubbed(str(error.reason), key))[:MAX_MESSAGE_CHARS]
    state = _state_of(error.code, code, message)
    return GeminiError(f"Gemini refused the request: HTTP {error.code} {code}: {message}", state, billed=False, code=code)


class _Attempt:
    """One request, to know whether it can have left this machine."""

    connected = False


def _tracked(connection_class, attempt):
    class Tracked(connection_class):
        def connect(self):
            super().connect()
            attempt.connected = True

    return Tracked


class _HttpHandler(urllib.request.HTTPHandler):
    def __init__(self, attempt):
        super().__init__()
        self.attempt = attempt

    def http_open(self, request):
        return self.do_open(_tracked(http.client.HTTPConnection, self.attempt), request)


class _HttpsHandler(urllib.request.HTTPSHandler):
    def __init__(self, attempt):
        super().__init__()
        self.attempt = attempt

    def https_open(self, request):
        return self.do_open(_tracked(http.client.HTTPSConnection, self.attempt), request)


class _NoRedirect(urllib.request.HTTPRedirectHandler):
    """A redirect is an error: urllib would send the key's header on to wherever it points."""

    def redirect_request(self, *args):
        return None


@dataclass(frozen=True)
class _Remembered:
    owner: bytes  # the hash of the key it is about
    status: GeneratorStatus
    until: float


class GeminiClient:
    """Asks the API. Any thread may ask the status while another creates. Nothing is ever sent twice: each create may be billed."""

    def __init__(self, base_url=None, clock=time.monotonic, timeout_s=CREATE_TIMEOUT_S, probe_timeout_s=PROBE_TIMEOUT_S):
        """`base_url` is for tests; it comes from no preset, no environment and no settings file."""
        self.base_url = (base_url or FACTS["baseUrl"]).rstrip("/")
        address = urllib.parse.urlsplit(self.base_url)
        self._loopback = address.hostname in LOOPBACK_HOSTS
        if address.scheme != "https" and not (address.scheme == "http" and self._loopback):
            raise ValueError(f"the Gemini address {self.base_url} must be https (plain http only to this machine)")
        self.clock = clock
        self.timeout_s = timeout_s
        self.probe_timeout_s = probe_timeout_s
        self._lock = threading.Lock()
        self._probe = None  # _Remembered: the last answer of the probe
        self._held = None  # _Remembered: what a create met

    def create(self, prompt, pictures=(), *, aspect_ratio, image_size, thinking):
        """One interaction asking for one picture: the prompt, then the `pictures` as (mime type, bytes) in order. Returns the
        Interaction, whatever its status; everything else is a GeminiError."""
        key, problem = read_key()
        if not key:
            raise GeminiError(problem, GeneratorState.NO_KEY, billed=False)
        inputs = [{"type": "text", "text": prompt}]
        inputs += [{"type": "image", "mime_type": kind, "data": base64.b64encode(data).decode("ascii")} for kind, data in pictures]
        body = {
            "model": FACTS["model"],
            "input": inputs,
            "response_format": {"type": "image", "aspect_ratio": aspect_ratio, "image_size": image_size},
            "generation_config": {"thinking_level": thinking},
            "store": False,  # the default keeps prompts and pictures on the service for weeks
        }
        try:
            answer = self._ask(FACTS["paths"]["create"], key, self.timeout_s, body)
        except GeminiError as error:
            self._remember(key, error)
            raise
        return parse_interaction(answer)

    def status(self):
        """The GeneratorStatus of key and model, from a free probe that is cached: may wait for it. `details` has the `model`."""
        key, problem = read_key()
        if not key:
            return self._status(GeneratorState.NO_KEY, problem)
        owner = _owner(key)
        with self._lock:
            known = self._known(owner)
        if known:
            return known
        try:
            self._ask(FACTS["paths"]["probe"].format(model=FACTS["model"]), key, self.probe_timeout_s)
            answer, kept = self._status(GeneratorState.READY), READY_CACHE_S
        except GeminiError as error:
            answer, kept = self._status(error.state, str(error)), FAILED_CACHE_S
        with self._lock:
            self._probe = _Remembered(owner, answer, self.clock() + kept)
            return self._known(owner)  # a create may have met something while the probe was away

    def _status(self, state, reason=""):
        return GeneratorStatus(state, reason, {"model": FACTS["model"]})

    def _known(self, owner):
        """Under the lock: what holds for this key, a create's refusal before the probe's answer; None when it must be asked."""
        for remembered in (self._held, self._probe):
            if remembered and remembered.owner == owner and self.clock() < remembered.until:
                return remembered.status
        return None

    def _remember(self, key, error):
        with self._lock:
            if error.state in (GeneratorState.QUOTA, GeneratorState.BILLING):
                self._held = _Remembered(_owner(key), self._status(error.state, str(error)), self.clock() + HOLD_S)
                self._probe = None
            elif error.state == GeneratorState.NO_KEY:
                self._probe = None

    def _ask(self, path, key, timeout_s, body=None):
        """The JSON object the API answers a GET, or a POST of `body`, with. Anything else is a GeminiError."""
        attempt = _Attempt()
        headers = {KEY_HEADER: key, REVISION_HEADER: FACTS["apiRevision"]}
        data = None
        if body is not None:
            headers["Content-Type"] = "application/json"
            data = json.dumps(body).encode("utf-8")
        handlers = [_NoRedirect(), _HttpHandler(attempt), _HttpsHandler(attempt)]
        if self._loopback:
            handlers.append(urllib.request.ProxyHandler({}))
        try:
            request = urllib.request.Request(f"{self.base_url}/{path}", data=data, headers=headers)
            with urllib.request.build_opener(*handlers).open(request, timeout=timeout_s) as response:
                payload = response.read(MAX_ANSWER_BYTES + 1)
        except urllib.error.HTTPError as error:
            raise _refusal(error, key) from None
        except (OSError, http.client.HTTPException, ValueError) as error:
            # `from None` here and above: a traceback must not print what the library said with the key in it
            reason = _scrubbed(str(getattr(error, "reason", error)) or type(error).__name__, key)[:MAX_MESSAGE_CHARS]
            if not attempt.connected:
                raise GeminiError(f"cannot reach Gemini at {self.base_url}: {reason}; nothing was sent", billed=False) from None
            raise GeminiError(f"Gemini's answer did not arrive: {reason}; the request may have been billed") from None
        if len(payload) > MAX_ANSWER_BYTES:
            raise GeminiError(f"Gemini's answer is over {MAX_ANSWER_BYTES} bytes; the request may have been billed")
        answer = _json_object(payload.replace(key.encode("ascii"), HIDDEN.encode("ascii")), key)
        if answer is None:
            raise GeminiError("Gemini's answer is no JSON object (cut off, or not the API's); the request may have been billed")
        return answer


def _owner(key):
    return hashlib.sha256(key.encode("ascii")).digest()
