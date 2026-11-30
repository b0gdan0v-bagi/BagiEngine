"""
The ComfyUI provider (tools/artgen/CLAUDE.md, "Generators"): what a job becomes on it (the workflow that runs it, the graph of one
seed, the provenance keys of that graph) and the client that runs a graph on a ComfyUI server.
"""

import copy
import json
import time
import urllib.error
import urllib.parse
import urllib.request
import uuid
from dataclasses import dataclass
from pathlib import Path

import artgen_preset
import artgen_reference
import artgen_setup
import comfyui_check
from artgen_generators import (
    Cancelled, Capabilities, GenerationError, Generator, GeneratorState, GeneratorStatus, Image, Output, RequestError, Session,
)
from artgen_ws import OP_TEXT, WebSocketClient, WebSocketClosed

REQUEST_TIMEOUT_S = 30.0
WS_POLL_S = 0.5
DEFAULT_RUN_TIMEOUT_S = 600.0
LOCAL_HOSTS = ("127.0.0.1", "localhost", "::1")
# Inputs whose values are model files: they go into the provenance.
MODEL_INPUT_NAMES = ("ckpt_name", "vae_name", "lora_name", "unet_name", "clip_name", "ipadapter_file", "control_net_name", "bg_removal_name")
UPLOAD_NAME_PREFIX = "artgen_ref_"
UPLOAD_HASH_CHARS = 16

CAPABILITIES = Capabilities(
    kinds=artgen_preset.KINDS,
    reference_modes=tuple(artgen_reference.MODES),
    reference_weight=True,
    max_references=1,
    negative=True,
    seed_reproduces=True,
    alpha_output=True,
    sizes=None,
    local_setup=True,
)


@dataclass
class ReferenceUse:
    """What `build_graph` needs of a job's reference: its mode and weight, the name ComfyUI got the picture under, and the
    workflow that runs it."""

    mode: str
    weight: float
    image_name: str
    workflow: object


def upload_name(picture):
    """Named by content (`sha256`, `extension`), so one picture is one file in ComfyUI's input folder however often it is used."""
    return f"{UPLOAD_NAME_PREFIX}{picture.sha256[:UPLOAD_HASH_CHARS]}{picture.extension}"


def build_graph(job, seed, reference=None):
    """The graph of one image: a copy of the job's workflow with its values in the named inputs. With a `reference` (ReferenceUse)
    it is the graph of the workflow that runs the mode, with the picture and the weight set; a workflow that takes a picture is
    refused without one."""
    workflow = reference.workflow if reference else job.settings
    if reference is None and artgen_preset.REFERENCE_IMAGE_INPUT in workflow.inputs:
        raise artgen_preset.PresetError(f"the workflow '{workflow.name}' needs a reference picture")
    graph = copy.deepcopy(workflow.graph)
    values = dict(job.params)
    if reference:
        weight_input = artgen_reference.MODES[reference.mode].weight_input
        if weight_input in values:
            raise artgen_preset.PresetError(f"\"{weight_input}\" is set by the reference weight, not in \"params\"")
        values[artgen_preset.REFERENCE_IMAGE_INPUT] = reference.image_name
        values[weight_input] = artgen_reference.weight_value(reference.mode, reference.weight)
    values["prompt"] = job.prompt
    values["seed"] = seed
    if job.negative:
        values["negative"] = job.negative
    if job.size is not None:
        values["width"], values["height"] = job.size
    for key, value in values.items():
        for node, name in workflow.targets(key):
            graph[node]["inputs"][name] = value
    output = graph[workflow.inputs[artgen_preset.OUTPUT_INPUT]]
    if "filename_prefix" in output.get("inputs", {}):
        output["inputs"]["filename_prefix"] = job.file_prefix
    return graph


def models_of(graph):
    """The model files a graph loads, as {input name: file}, for the provenance."""
    found = {}
    for node in graph.values():
        for name, value in node.get("inputs", {}).items():
            if name in MODEL_INPUT_NAMES and isinstance(value, str):
                found.setdefault(name, [])
                if value not in found[name]:
                    found[name].append(value)
    return found


class ComfyUIPlan:
    """What a job is for ComfyUI, found from files alone: no server is asked, so the fake generator records the same of a run. A job
    no graph can be built of is refused here."""

    def __init__(self, job):
        self.job = job
        self.reference = job.references[0] if job.references else None
        base = job.settings
        if self.reference is not None:
            self.workflow = artgen_reference.effective_workflow(base, self.reference.mode, base.game_root)
        elif artgen_preset.REFERENCE_IMAGE_INPUT in base.inputs:
            raise RequestError(f"the workflow '{base.name}' needs a reference picture and the request has none")
        else:
            self.workflow = base
        self.graph(0)

    def graph(self, seed, image_name=""):
        use = None
        if self.reference is not None:
            use = ReferenceUse(self.reference.mode, self.reference.weight, image_name, self.workflow)
        return build_graph(self.job, seed, use)

    def provenance(self, graph):
        """The workflow named is the one that ran, the mapped one of a reference, so a variant can be made again alone."""
        keys = {"models": models_of(graph), "workflow": self.workflow.name, "workflowHash": self.workflow.hash}
        if self.reference is not None:
            keys["reference"] = {"workflow": self.workflow.name}
        return keys


class ComfyUISession(Session):
    def __init__(self, generator, job):
        self.generator = generator
        self.plan = ComfyUIPlan(job)
        self.image_name = ""

    def start(self, status):
        kinds = status.details.get("kinds")
        reference = self.plan.reference
        if kinds is not None:
            kind = self.plan.job.kind
            if kind not in kinds:
                raise RequestError(f"the generator makes no {kind}: its models are missing (artgen_setup.py install --{kind})")
            needed = artgen_reference.MODES[reference.mode].kind if reference else None
            if needed is not None and needed not in kinds:
                raise RequestError(
                    f"the generator cannot run the reference mode '{reference.mode}': its models or custom node are missing "
                    f"(python tools/artgen/artgen_setup.py install --{needed})"
                )
        if reference:
            self.image_name = self.generator.upload_image(reference.data, upload_name(reference))

    def run(self, seed, on_progress=None, cancel=None):
        graph = self.plan.graph(seed, self.image_name)
        images = self.generator.run(graph, on_progress=on_progress, cancel=cancel)
        return Output(images, self.plan.provenance(graph))


def combo_choices(object_info):
    """{node class: {input: [values]}} of the combo inputs in ComfyUI's /object_info: `[[values], {...}]`, or the newer
    `["COMBO", {"options": [values]}]`."""
    found = {}
    for node_class, info in (object_info or {}).items():
        inputs = (info or {}).get("input", {}) if isinstance(info, dict) else {}
        for group in ("required", "optional"):
            for name, spec in (inputs.get(group) or {}).items():
                if not isinstance(spec, list) or not spec:
                    continue
                values = None
                if isinstance(spec[0], list):
                    values = spec[0]
                elif spec[0] == "COMBO" and len(spec) > 1 and isinstance(spec[1], dict):
                    values = spec[1].get("options")
                if isinstance(values, list) and all(isinstance(v, (str, int, float)) for v in values):
                    found.setdefault(node_class, {})[name] = values
    return found


def default_install_root(settings_path=comfyui_check.LOCAL_SETTINGS):
    """Where a local ComfyUI is installed (`artgen_setup.default_root`)."""
    return artgen_setup.default_root(settings_path)


class ComfyUIGenerator(Generator):
    name = "comfyui"
    capabilities = CAPABILITIES

    def __init__(self, url, install_root=None, manifest=None):
        self.url = url.rstrip("/")
        self.install_root = Path(install_root) if install_root else None
        self.manifest = manifest or comfyui_check.load_manifest()
        self._version = None

    def _http(self, path, data=None, raw=False, form=None):
        """A GET, or a POST of `data` as JSON, or of `form` (body, content type) as it is."""
        body, content_type = form if form else (None if data is None else json.dumps(data).encode("utf-8"), "application/json")
        request = urllib.request.Request(f"{self.url}{path}", data=body, headers={"Content-Type": content_type} if body else {})
        try:
            with urllib.request.urlopen(request, timeout=REQUEST_TIMEOUT_S) as response:
                payload = response.read()
        except urllib.error.HTTPError as error:
            raise GenerationError(f"ComfyUI refused {path}: HTTP {error.code}: {error.read().decode('utf-8', 'replace')[:800]}") from error
        except (urllib.error.URLError, ConnectionError, TimeoutError) as error:
            raise GenerationError(f"ComfyUI at {self.url} does not answer: {getattr(error, 'reason', error)}") from error
        return payload if raw else json.loads(payload.decode("utf-8") or "null")

    def status(self):
        report = comfyui_check.check(self.url, self.manifest)
        details = {"url": self.url, "version": report.get("version"), "warnings": report["warnings"], "kinds": report.get("kinds", [])}
        if report["reachable"]:
            self._version = report.get("version")
            if report["ready"]:
                return GeneratorStatus(GeneratorState.READY, "", details)
            return GeneratorStatus(GeneratorState.NOT_INSTALLED, "; ".join(report["problems"]), details)
        host = urllib.parse.urlparse(self.url).hostname
        if host not in LOCAL_HOSTS:
            return GeneratorStatus(GeneratorState.NOT_RUNNING, f"ComfyUI at {self.url} does not answer", details)
        root = self.install_root
        if root is not None and (root / "ComfyUI" / "main.py").is_file():
            details["installRoot"] = str(root)
            return GeneratorStatus(GeneratorState.NOT_RUNNING, f"ComfyUI is installed in {root} but not started (artgen_setup.py start)", details)
        where = f" in {root}" if root else ""
        return GeneratorStatus(GeneratorState.NOT_INSTALLED, f"no ComfyUI installed{where} (artgen_setup.py install)", details)

    def info(self):
        if self._version is None:
            try:
                self._version = self._http("/system_stats").get("system", {}).get("comfyui_version")
            except GenerationError:
                pass
        return {"name": self.name, "version": self._version, "url": self.url}

    def choices(self):
        try:
            return combo_choices(self._http("/object_info"))
        except (GenerationError, ValueError):
            return {}

    def open(self, job):
        return ComfyUISession(self, job)

    def upload_image(self, data, name):
        """Hands a picture to ComfyUI's input folder and returns the name to put into the graph."""
        if not name or any(c in name for c in '"\r\n\\/'):
            raise GenerationError(f"ComfyUI: '{name}' is not a file name for an upload")
        boundary = uuid.uuid4().hex
        parts = [
            (f'Content-Disposition: form-data; name="image"; filename="{name}"\r\nContent-Type: application/octet-stream', data),
            ('Content-Disposition: form-data; name="type"', b"input"),
            ('Content-Disposition: form-data; name="overwrite"', b"true"),
        ]
        body = b"".join(f"--{boundary}\r\n{head}\r\n\r\n".encode("utf-8") + payload + b"\r\n" for head, payload in parts)
        body += f"--{boundary}--\r\n".encode("utf-8")
        answer = self._http("/upload/image", form=(body, f"multipart/form-data; boundary={boundary}"))
        if not isinstance(answer, dict) or not isinstance(answer.get("name"), str):
            raise GenerationError(f"ComfyUI answered the upload of '{name}' without a name: {json.dumps(answer)[:200]}")
        return f"{answer['subfolder']}/{answer['name']}" if answer.get("subfolder") else answer["name"]

    def _open_progress(self, client_id):
        parsed = urllib.parse.urlparse(self.url)
        try:
            return WebSocketClient(parsed.hostname, parsed.port or 80, f"/ws?clientId={client_id}")
        except (OSError, WebSocketClosed):
            return None  # progress is a nicety: the run still finishes through /history

    def run(self, graph, on_progress=None, cancel=None, timeout_s=DEFAULT_RUN_TIMEOUT_S, clock=time.monotonic):
        client_id = uuid.uuid4().hex
        ws = self._open_progress(client_id)
        try:
            answer = self._http("/prompt", {"prompt": graph, "client_id": client_id})
            if answer.get("node_errors"):
                raise GenerationError(f"ComfyUI refused the graph: {json.dumps(answer['node_errors'])[:800]}")
            prompt_id = answer["prompt_id"]
            try:
                return self._wait(prompt_id, ws, on_progress, cancel, timeout_s, clock)
            except KeyboardInterrupt:
                self._cancel(prompt_id)
                raise
        finally:
            if ws is not None:
                ws.close()

    def _wait(self, prompt_id, ws, on_progress, cancel, timeout_s, clock):
        started = clock()
        while True:
            if cancel is not None and cancel.is_set():
                self._cancel(prompt_id)
                raise Cancelled()
            if clock() - started > timeout_s:
                self._cancel(prompt_id)
                raise GenerationError(f"no image after {timeout_s:.0f} s")
            if ws is None:
                entry = self._http(f"/history/{prompt_id}").get(prompt_id)
                if entry:
                    status = entry.get("status", {})
                    if status.get("status_str") == "error":
                        raise GenerationError(f"ComfyUI failed: {json.dumps(status.get('messages', []))[:800]}")
                    if status.get("completed"):
                        return self._images(prompt_id)
                time.sleep(WS_POLL_S)
                continue
            try:
                message = ws.recv(WS_POLL_S)
            except (OSError, WebSocketClosed):
                ws = None  # the stream broke: finish by polling /history
                continue
            if message is None or message[0] != OP_TEXT:
                continue  # binary frames are previews
            event = json.loads(message[1].decode("utf-8"))
            data = event.get("data") or {}
            if data.get("prompt_id") not in (None, prompt_id):
                continue
            kind = event.get("type")
            if kind == "progress" and on_progress:
                on_progress(data.get("value", 0), data.get("max", 0))
            elif kind == "execution_error":
                raise GenerationError(f"ComfyUI failed: {data.get('exception_message', data)}")
            elif kind == "execution_interrupted":
                raise Cancelled()
            elif kind in ("executing", "execution_success") and data.get("prompt_id") == prompt_id and data.get("node") is None:
                return self._images(prompt_id)

    def _images(self, prompt_id):
        entry = self._http(f"/history/{prompt_id}").get(prompt_id) or {}
        images = []
        for output in entry.get("outputs", {}).values():
            # SaveImage reports "images", SaveAudio "audio"; both are fetched by /view
            for image in output.get("images", []) + output.get("audio", []):
                if image.get("type") != "output":
                    continue
                query = urllib.parse.urlencode({k: image.get(k, "") for k in ("filename", "subfolder", "type")})
                images.append(Image(self._http(f"/view?{query}", raw=True), image["filename"]))
        if not images:
            raise GenerationError("ComfyUI finished without an output file (does the workflow end in SaveImage or SaveAudio?)")
        return images

    def _cancel(self, prompt_id):
        # A queued prompt is deleted; a running one is interrupted (/interrupt names it, so another client's run stays).
        for path, data in (("/queue", {"delete": [prompt_id]}), ("/interrupt", {"prompt_id": prompt_id})):
            try:
                self._http(path, data, raw=True)
            except GenerationError:
                pass
