"""
The ComfyUI provider (tools/artgen/CLAUDE.md, "Generators"): its workflows, the check of its part of a preset, what a job becomes
on it (the workflow that runs it, the graph of one seed, the provenance keys of that graph) and the client that runs a graph on a
ComfyUI server.

A preset names a workflow, which is looked up in `<app root>/artgen/workflows/` first and in the engine's `tools/artgen/workflows/`
next: `<name>.json` is the graph in ComfyUI's API format, `<name>.inputs.json` names its inputs (`"prompt": ["6", "text"]`: node id
and input). The preset gives values only by those names, so a preset never knows node ids and one workflow serves many presets.
"""

import copy
import hashlib
import json
import time
import urllib.error
import urllib.parse
import urllib.request
import uuid
from dataclasses import dataclass, field
from pathlib import Path

import artgen_preset
import artgen_reference
import artgen_setup
import comfyui_check
from artgen_generators import (
    Cancelled, Capabilities, GenerationError, Generator, GeneratorState, GeneratorStatus, Image, Output, ProviderSpec, RequestError,
    Session,
)
from artgen_ws import OP_TEXT, WebSocketClient, WebSocketClosed

REQUEST_TIMEOUT_S = 30.0
WS_POLL_S = 0.5
HISTORY_POLL_S = 0.1
# How long the history entry of a prompt may lag behind the message that says it is done
HISTORY_WAIT_S = 30.0
DEFAULT_RUN_TIMEOUT_S = 600.0
LOCAL_HOSTS = ("127.0.0.1", "localhost", "::1")
ENGINE_WORKFLOWS = Path(__file__).resolve().parent / "workflows"
# The input of a workflow that takes the reference picture
REFERENCE_IMAGE_INPUT = "reference_image"
# Named inputs the service fills itself; a preset sets the rest through "params".
SERVICE_INPUTS = ("prompt", "negative", "seed", "width", "height", REFERENCE_IMAGE_INPUT)
PROMPT_INPUT = "prompt"
REQUIRED_INPUTS = (PROMPT_INPUT, "seed")
# The output node is named too: the job's file prefix goes there and its images (or sounds) are read from it.
OUTPUT_INPUT = "output"
# Keys of `.inputs.json` that are no inputs: "kind" is what the workflow makes (a preset of another kind cannot use it),
# "reference" its map of modes to the workflows that run them
RESERVED_KEYS = (OUTPUT_INPUT, artgen_preset.KIND_KEY, artgen_preset.REFERENCE_KEY)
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
class Workflow:
    name: str
    path: Path
    graph: dict
    inputs: dict  # named input -> [node id, input name], or a list of them when one value goes to several nodes
    source: str = artgen_preset.SOURCE_ENGINE
    kind: str = artgen_preset.KIND_IMAGE
    reference: dict = field(default_factory=dict)  # reference mode -> the workflow that runs it
    app_root: Path | None = None  # what it was looked up under: the workflows of its map are looked up the same way

    def targets(self, key):
        """Every [node id, input name] the named input sets."""
        target = self.inputs[key]
        return target if isinstance(target[0], list) else [target]

    @property
    def hash(self):
        """Of the template and its input names: two images with the same hash ran the same graph apart from the values."""
        text = json.dumps({"graph": self.graph, "inputs": self.inputs}, sort_keys=True, separators=(",", ":"))
        return hashlib.sha256(text.encode("utf-8")).hexdigest()

    def default_of(self, key):
        """The graph's own value of a named input, None when the workflow does not name it."""
        if key not in self.inputs:
            return None
        node, name = self.targets(key)[0]
        return self.graph[node]["inputs"][name]

    def describe(self, choices=None):
        """What the editor's form needs: every named input but the output, with the graph's own value as its default, and the values
        the generator offers for a combo input (`choices`: {node class: {input name: [values]}}, from ComfyUI's /object_info)."""
        inputs = {}
        for key in self.inputs:
            if key in RESERVED_KEYS:
                continue
            target = self.targets(key)[0]
            node = self.graph[target[0]]
            entry = {"default": node["inputs"][target[1]]}
            offered = (choices or {}).get(node.get("class_type"), {}).get(target[1])
            if offered:
                entry["choices"] = list(offered)
            inputs[key] = entry
        return {"name": self.name, "source": self.source, "kind": self.kind, "inputs": inputs}


def _check_reference_map(base, inputs_path, app_root):
    """Every workflow the map names must load, make the same kind and take the picture. An image mode's also takes its weight and
    keeps every named input of `base`, so a preset's `params` work with or without a reference. A model's mode replaces the text
    part of `base`, inputs and all."""
    for mode, name in base.reference.items():
        reference_mode = artgen_reference.MODES[mode]
        if reference_mode.of_model and base.kind != artgen_preset.KIND_MODEL:
            raise artgen_preset.PresetError(
                f"{inputs_path}: the reference mode '{mode}' is mapped from a model workflow only, and '{base.name}' makes {base.kind}")
        where = f"{inputs_path}: the workflow '{name}' for the reference mode '{mode}'"
        try:
            mapped = load_workflow(name, app_root, mapped=True)
        except artgen_preset.PresetError as error:
            raise artgen_preset.PresetError(f"{inputs_path}: the reference mode '{mode}': {error}") from error
        if mapped.kind != base.kind:
            raise artgen_preset.PresetError(f"{where} makes {mapped.kind}, not {base.kind}")
        if mapped.reference:
            raise artgen_preset.PresetError(f"{where} has a reference map of its own")
        for needed in (REFERENCE_IMAGE_INPUT, reference_mode.weight_input):
            if needed is not None and needed not in mapped.inputs:
                raise artgen_preset.PresetError(f"{where} does not name the input '{needed}'")
        if reference_mode.of_model:
            continue
        for key in base.inputs:
            if key not in RESERVED_KEYS and key not in mapped.inputs:
                raise artgen_preset.PresetError(f"{where} does not name the input '{key}' of '{base.name}'")


def load_workflow(name, app_root=None, mapped=False):
    """`mapped` loads a workflow a reference map names: it is not checked for a map of its own (the caller refuses one)."""
    folders = artgen_preset.folders(app_root, "workflows", ENGINE_WORKFLOWS)
    for folder, source in folders:
        path = folder / f"{name}.json"
        if path.is_file():
            break
    else:
        raise artgen_preset.PresetError(f"no workflow '{name}' in {', '.join(str(f) for f, _ in folders)}")
    graph = artgen_preset.read_json(path)
    inputs_path = folder / f"{name}.inputs.json"
    if not inputs_path.is_file():
        raise artgen_preset.PresetError(f"{path}: the workflow has no {inputs_path.name} naming its inputs")
    inputs = artgen_preset.read_json(inputs_path)
    if not isinstance(graph, dict) or not isinstance(inputs, dict):
        raise artgen_preset.PresetError(f"{path}: the graph and its inputs must be JSON objects")
    kind = inputs.get(artgen_preset.KIND_KEY, artgen_preset.KIND_IMAGE)
    if kind not in artgen_preset.KINDS:
        raise artgen_preset.PresetError(f"{inputs_path}: \"kind\" must be one of {', '.join(artgen_preset.KINDS)}")
    reference = inputs.get(artgen_preset.REFERENCE_KEY, {})
    if not isinstance(reference, dict) or not all(m in artgen_reference.MODES and isinstance(n, str) and n for m, n in reference.items()):
        modes = ", ".join(artgen_reference.MODES)
        raise artgen_preset.PresetError(f"{inputs_path}: \"{artgen_preset.REFERENCE_KEY}\" must map reference modes ({modes}) to workflow names")
    for key, target in inputs.items():
        if key in (artgen_preset.KIND_KEY, artgen_preset.REFERENCE_KEY):
            continue
        if key == OUTPUT_INPUT:
            if target not in graph:
                raise artgen_preset.PresetError(f"{inputs_path}: the output node '{target}' is not in the graph")
            continue
        targets = target if isinstance(target, list) and target and isinstance(target[0], list) else [target]
        for one in targets:
            if not (isinstance(one, list) and len(one) == 2 and one[0] in graph):
                raise artgen_preset.PresetError(f"{inputs_path}: '{key}' must be [node id, input name] of a node of the graph, or a list of them")
            if one[1] not in graph[one[0]].get("inputs", {}):
                raise artgen_preset.PresetError(f"{inputs_path}: node {one[0]} has no input '{one[1]}' for '{key}'")
    # A model made from a picture has no text to take
    from_picture = kind == artgen_preset.KIND_MODEL and REFERENCE_IMAGE_INPUT in inputs
    for key in REQUIRED_INPUTS + (OUTPUT_INPUT,):
        if key == PROMPT_INPUT and from_picture:
            continue
        if key not in inputs:
            raise artgen_preset.PresetError(f"{inputs_path}: the input '{key}' is not named")
    workflow = Workflow(name=name, path=path, graph=graph, inputs=inputs, source=source, kind=kind, reference=dict(reference),
                        app_root=app_root)
    if not mapped:
        _check_reference_map(workflow, inputs_path, app_root)
    return workflow


def find_workflows(app_root=None):
    """Every workflow the app can use, by name (the app's of a name wins); a broken one is its artgen_preset.PresetError."""
    names = {}
    for folder, _ in reversed(artgen_preset.folders(app_root, "workflows", ENGINE_WORKFLOWS)):
        for path in sorted(folder.glob("*.json")) if folder.is_dir() else []:
            if not path.name.endswith(".inputs.json"):
                names[path.stem] = True
    found = {}
    for name in sorted(names):
        try:
            found[name] = load_workflow(name, app_root)
        except artgen_preset.PresetError as error:
            found[name] = error
    return found


def modes_of(workflow):
    """The reference modes a workflow can run: the mapped ones, and its own when it takes the picture itself."""
    modes = list(workflow.reference)
    if REFERENCE_IMAGE_INPUT in workflow.inputs:
        model = workflow.kind == artgen_preset.KIND_MODEL
        modes += [m for m, mode in artgen_reference.MODES.items()
                  if mode.of_model == model and (model or mode.weight_input in workflow.inputs) and m not in modes]
    return modes


def effective_workflow(workflow, mode, app_root=None):
    """The workflow that runs `mode` for a preset that names `workflow`: the mapped one, else the workflow itself when it takes
    the picture and the mode's weight, else a PresetError naming the modes it has."""
    if mode in workflow.reference:
        return load_workflow(workflow.reference[mode], app_root)
    if mode in modes_of(workflow):
        return workflow
    has = ", ".join(modes_of(workflow)) or "none"
    raise artgen_preset.PresetError(f"the workflow '{workflow.name}' cannot run the reference mode '{mode}' (its modes: {has})")


class ComfyUISpec(ProviderSpec):
    name = "comfyui"
    title = "ComfyUI"
    capabilities = CAPABILITIES
    has_workflows = True

    def check_preset(self, data, label, app_root=None):
        """(kind, the preset's Workflow). The inputs of the form are the workflow's (Workflow.describe)."""
        PresetError = artgen_preset.PresetError
        key = artgen_preset.WORKFLOW_KEY
        if not isinstance(data.get(key), str) or not data[key]:
            raise PresetError(f"{label}: \"{key}\" is required")
        try:
            workflow = load_workflow(data[key], app_root)
        except PresetError as error:
            raise PresetError(f"{label}: {error}") from error
        kind = data.get(artgen_preset.KIND_KEY, workflow.kind)
        self.check_kind(kind, label)
        if kind != workflow.kind:
            article = "a" if kind == artgen_preset.KIND_MODEL else "an"
            raise PresetError(f"{label}: {article} {kind} preset cannot use the workflow '{workflow.name}', which makes {workflow.kind}")
        size = data.get("size")
        if kind == artgen_preset.KIND_AUDIO and size is not None:
            raise PresetError(f"{label}: \"size\" is for an image; a sound has \"params\": {{\"duration\": seconds}}")
        if kind == artgen_preset.KIND_IMAGE and size is not None and not ("width" in workflow.inputs and "height" in workflow.inputs):
            raise PresetError(f"{label}: the workflow '{workflow.name}' has no width and height inputs for \"size\"")
        if data.get("negative") and "negative" not in workflow.inputs:
            raise PresetError(f"{label}: the workflow '{workflow.name}' has no negative input")
        params = data.get("params", {})
        duration = artgen_preset.DURATION_INPUT
        if kind == artgen_preset.KIND_IMAGE and duration in params:
            raise PresetError(f"{label}: \"duration\" is for a sound, not an image")
        if kind == artgen_preset.KIND_AUDIO and duration in params and not (type(params[duration]) in (int, float) and params[duration] > 0):
            raise PresetError(f"{label}: \"duration\" must be a positive number of seconds")
        for key in params:
            if key in SERVICE_INPUTS or key in RESERVED_KEYS:
                raise PresetError(f"{label}: \"{key}\" is set by the service or by \"size\", not in \"params\"")
            if key not in workflow.inputs:
                known = ", ".join(k for k in workflow.inputs if k not in SERVICE_INPUTS and k not in RESERVED_KEYS)
                raise PresetError(f"{label}: the workflow '{workflow.name}' has no input '{key}' (it has: {known})")
        return kind, workflow

    def check_preset_reference(self, mode, settings, label):
        try:
            effective_workflow(settings, mode, settings.app_root)
        except artgen_preset.PresetError as error:
            raise artgen_preset.PresetError(f"{label}: {error}") from error


SPEC = ComfyUISpec()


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
    it is the graph of the workflow that runs the mode, with the picture and the mode's weight, if it has one, set; a workflow that
    takes a picture is refused without one."""
    workflow = reference.workflow if reference else job.settings
    if reference is None and REFERENCE_IMAGE_INPUT in workflow.inputs:
        raise artgen_preset.PresetError(f"the workflow '{workflow.name}' needs a reference picture")
    graph = copy.deepcopy(workflow.graph)
    values = dict(job.params)
    mode = artgen_reference.MODES[reference.mode] if reference else None
    if mode:
        values[REFERENCE_IMAGE_INPUT] = reference.image_name
    if mode and mode.weight_input:
        if mode.weight_input in values:
            raise artgen_preset.PresetError(f"\"{mode.weight_input}\" is set by the reference weight, not in \"params\"")
        values[mode.weight_input] = artgen_reference.weight_value(reference.mode, reference.weight)
    values[PROMPT_INPUT] = job.prompt
    values["seed"] = seed
    if job.negative:
        values["negative"] = job.negative
    if job.size is not None:
        values["width"], values["height"] = job.size
    if mode and mode.of_model:
        # The preset's values are its base workflow's: what only the replaced text part took has no place here
        values = {key: value for key, value in values.items() if key in workflow.inputs}
    for key, value in values.items():
        for node, name in workflow.targets(key):
            graph[node]["inputs"][name] = value
    output = graph[workflow.inputs[OUTPUT_INPUT]]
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
            self.workflow = effective_workflow(base, self.reference.mode, base.app_root)
        elif REFERENCE_IMAGE_INPUT in base.inputs:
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
        if PROMPT_INPUT not in self.workflow.inputs:
            keys["prompt"] = keys["negative"] = ""  # the preset's texts made nothing of this file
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
    unanswered = GeneratorState.NOT_RUNNING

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
                        return self._images(prompt_id, clock)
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
                return self._images(prompt_id, clock)

    def _finished_entry(self, prompt_id, clock):
        """The history entry of a prompt ComfyUI said is done. `execution_success` is sent before the entry is written, so the
        first read may find none."""
        deadline = clock() + HISTORY_WAIT_S
        while True:
            entry = self._http(f"/history/{prompt_id}").get(prompt_id)
            if entry:
                return entry
            if clock() >= deadline:
                raise GenerationError(f"ComfyUI finished the prompt, but {HISTORY_WAIT_S:.0f} s later its history has no entry of it")
            time.sleep(HISTORY_POLL_S)

    def _images(self, prompt_id, clock):
        entry = self._finished_entry(prompt_id, clock)
        images = []
        for output in entry.get("outputs", {}).values():
            # SaveImage reports "images", SaveAudio "audio", SaveGLB "3d"; all are fetched by /view
            for image in output.get("images", []) + output.get("audio", []) + output.get("3d", []):
                if image.get("type") != "output":
                    continue
                query = urllib.parse.urlencode({k: image.get(k, "") for k in ("filename", "subfolder", "type")})
                images.append(Image(self._http(f"/view?{query}", raw=True), image["filename"]))
        if not images:
            raise GenerationError("ComfyUI finished without an output file (does the workflow end in SaveImage, SaveAudio or SaveGLB?)")
        return images

    def _cancel(self, prompt_id):
        # A queued prompt is deleted; a running one is interrupted (/interrupt names it, so another client's run stays).
        for path, data in (("/queue", {"delete": [prompt_id]}), ("/interrupt", {"prompt_id": prompt_id})):
            try:
                self._http(path, data, raw=True)
            except GenerationError:
                pass
