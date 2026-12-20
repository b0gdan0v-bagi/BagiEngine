"""comfyui_check.py against a fake ComfyUI (http.server on port 0), and the shape of the manifest and the test workflow."""

import json
import re
import socket
import sys
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

import pytest

ARTGEN_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ARTGEN_DIR))

import comfyui_check  # noqa: E402

MANIFEST = comfyui_check.load_manifest()


class FakeComfy:
    """The endpoints the check uses, with the state a test sets."""

    def __init__(self):
        self.version = MANIFEST["comfyui"]["version"]
        self.device_type = "cuda"
        self.models = {}
        for m in MANIFEST["models"]:
            self.models.setdefault(m["folder"], []).append(m["name"])
        self.nodes = {name for node in MANIFEST["customNodes"] for name in node["nodes"]}
        self.missing_folders = set()  # answer 404, as ComfyUI does for a folder only a custom node registers
        self.history_polls_before_done = 1
        self.fail_generation = False
        self.output = ("images", "artgen_check_00001_.png")  # the history key of the output node and its file
        self.prompts = []
        self._polls = 0

    def handle(self, method, path, body):
        if method == "GET" and path == "/system_stats":
            return 200, {"system": {"comfyui_version": self.version},
                         "devices": [{"name": "fake gpu", "type": self.device_type, "vram_total": 8 << 30, "vram_free": 7 << 30}]}
        if method == "GET" and path.startswith("/models/"):
            folder = path[len("/models/"):]
            if folder in self.missing_folders:
                return 404, {"error": path}
            return 200, self.models.get(folder, [])
        if method == "GET" and path.startswith("/object_info/"):
            node_class = path[len("/object_info/"):]
            return 200, {node_class: {"input": {}}} if node_class in self.nodes else {}
        if method == "POST" and path == "/prompt":
            self.prompts.append(body["prompt"])
            return 200, {"prompt_id": "p1", "number": 0}
        if method == "GET" and path == "/history/p1":
            self._polls += 1
            if self._polls <= self.history_polls_before_done:
                return 200, {}
            if self.fail_generation:
                return 200, {"p1": {"status": {"status_str": "error", "completed": False, "messages": [["execution_error", {}]]}}}
            return 200, {"p1": {"status": {"status_str": "success", "completed": True},
                                "outputs": {"9": {self.output[0]: [{"filename": self.output[1], "type": "output"}]}}}}
        return 404, {"error": path}


@pytest.fixture
def fake(monkeypatch):
    state = FakeComfy()

    class Handler(BaseHTTPRequestHandler):
        def _answer(self, method):
            length = int(self.headers.get("Content-Length") or 0)
            body = json.loads(self.rfile.read(length)) if length else None
            code, payload = state.handle(method, self.path, body)
            data = json.dumps(payload).encode()
            self.send_response(code)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)

        def do_GET(self):
            self._answer("GET")

        def do_POST(self):
            self._answer("POST")

        def log_message(self, *args):
            pass

    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
    monkeypatch.setattr(comfyui_check, "POLL_INTERVAL_S", 0.0)
    state.url = f"http://127.0.0.1:{server.server_address[1]}"
    yield state
    server.shutdown()
    server.server_close()


def closed_port_url():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return f"http://127.0.0.1:{s.getsockname()[1]}"


def test_ready_when_every_model_is_there(fake):
    report = comfyui_check.check(fake.url, MANIFEST)
    assert report["reachable"] and report["ready"]
    assert report["problems"] == [] and report["warnings"] == []
    assert all(m["present"] for m in report["models"])


def test_missing_model_is_not_ready(fake):
    fake.models["vae"] = []
    report = comfyui_check.check(fake.url, MANIFEST)
    assert report["reachable"] and not report["ready"]
    assert any("sdxl.vae.safetensors" in p for p in report["problems"])


def test_other_version_and_cpu_only_warn(fake):
    fake.version = "0.1.0"
    fake.device_type = "cpu"
    report = comfyui_check.check(fake.url, MANIFEST)
    assert report["ready"]
    assert len(report["warnings"]) == 2


def test_unreachable_exit_code():
    assert comfyui_check.main(["--url", closed_port_url()]) == comfyui_check.EXIT_UNREACHABLE


def test_exit_codes_and_json(fake, capsys):
    assert comfyui_check.main(["--url", fake.url, "--json"]) == comfyui_check.EXIT_READY
    assert json.loads(capsys.readouterr().out)["ready"] is True
    fake.models["checkpoints"] = []
    assert comfyui_check.main(["--url", fake.url]) == comfyui_check.EXIT_NOT_READY


def test_generate_sends_the_workflow_and_returns_the_files(fake, capsys):
    assert comfyui_check.main(["--url", fake.url, "--generate", "--json"]) == comfyui_check.EXIT_READY
    report = json.loads(capsys.readouterr().out)
    assert report["generation"]["files"] == ["artgen_check_00001_.png"]
    sent, = fake.prompts
    original = json.loads(comfyui_check.WORKFLOW.read_text(encoding="utf-8"))
    assert sent["3"]["inputs"]["seed"] != original["3"]["inputs"]["seed"]
    sent["3"]["inputs"]["seed"] = original["3"]["inputs"]["seed"]
    assert sent == original


def test_generate_model_queues_the_trellis2_workflow_with_fresh_seeds_and_needs_its_models(fake, capsys):
    fake.output = ("3d", "artgen_check_model_00001_.glb")
    assert comfyui_check.main(["--url", fake.url, "--generate", "model", "--json"]) == comfyui_check.EXIT_READY
    assert json.loads(capsys.readouterr().out)["generation"]["files"] == ["artgen_check_model_00001_.glb"]
    sent, = fake.prompts
    original = json.loads(comfyui_check.MODEL_WORKFLOW.read_text(encoding="utf-8"))
    assert all(sent[n]["inputs"]["seed"] != node["inputs"]["seed"] for n, node in original.items() if "seed" in node["inputs"])
    for model in [m for m in MANIFEST["models"] if m.get("kind") == "model"]:
        fake.models[model["folder"]].remove(model["name"])
    fake.prompts.clear()
    assert comfyui_check.main(["--url", fake.url, "--generate", "model", "--json"]) == comfyui_check.EXIT_NOT_READY
    assert any("install --model" in p for p in json.loads(capsys.readouterr().out)["problems"]) and fake.prompts == []


def test_failed_generation_is_not_ready(fake):
    fake.fail_generation = True
    assert comfyui_check.main(["--url", fake.url, "--generate"]) == comfyui_check.EXIT_NOT_READY


def test_generation_times_out(fake):
    fake.history_polls_before_done = 10**9
    ticks = iter(range(10**6))
    with pytest.raises(RuntimeError, match="no image"):
        comfyui_check.generate(fake.url, {}, timeout_s=3, clock=lambda: next(ticks), sleep=lambda s: None)


def test_url_order(tmp_path):
    settings = tmp_path / "local.json"
    assert comfyui_check.resolve_url(None, {}, settings) == comfyui_check.DEFAULT_URL
    settings.write_text(json.dumps({"comfyuiUrl": "http://from-file:1/"}), encoding="utf-8")
    assert comfyui_check.resolve_url(None, {}, settings) == "http://from-file:1"
    assert comfyui_check.resolve_url(None, {"COMFYUI_URL": "http://from-env:2"}, settings) == "http://from-env:2"
    assert comfyui_check.resolve_url("http://cli:3", {"COMFYUI_URL": "http://from-env:2"}, settings) == "http://cli:3"


SHA256 = re.compile(r"^[0-9a-f]{64}$")


def test_manifest_pins_every_download():
    comfy = MANIFEST["comfyui"]
    assert re.match(r"^[0-9a-f]{40}$", comfy["commit"]) and comfy["repo"].startswith("https://")
    assert comfy["platforms"]
    for key, variant in comfy["platforms"].items():
        assert variant["kind"] in ("portable", "source"), key
        if variant["kind"] == "portable":
            # A release asset of the pinned version, never `latest`: the hash must stay true.
            assert SHA256.match(variant["sha256"]) and variant["size"] > 0, key
            assert f"/v{comfy['version']}/" in variant["url"] and variant["url"].endswith("/" + variant["asset"]), key
    names = set()
    for model in MANIFEST["models"]:
        # A gated model's hash is shown only to an account with access: the install reads it with the owner's token until it is pinned
        assert (SHA256.match(model["sha256"]) if not model.get("gated") or model["sha256"] else True) and model["size"] > 0, model["name"]
        assert model.get("kind", "image") in ("image", "audio", "style", "structure", "model"), model["name"]
        # A model installed on some platforms only names keys of the manifest; a licence text that travels with it is in this checkout
        assert set(model.get("platforms", comfy["platforms"])) <= set(comfy["platforms"]), model["name"]
        if "licenceText" in model:
            assert (ARTGEN_DIR / model["licenceText"]).is_file(), model["licenceText"]
        # A Hugging Face URL names a commit, never a branch: the hash must stay true.
        assert re.search(r"/resolve/[0-9a-f]{40}/", model["url"]), model["url"]
        assert model["url"].endswith(Path(model["name"]).suffix)
        assert model["licence"] and model["source"]
        assert (model["folder"], model["name"]) not in names
        names.add((model["folder"], model["name"]))
    structure = [m for m in MANIFEST["models"] if m.get("kind") == "structure"]
    assert structure and all(m["folder"] == "controlnet" for m in structure)
    # A custom node is fetched by git at a pinned commit, never a branch: the commit is its integrity check
    nodes = set()
    for node in MANIFEST["customNodes"]:
        assert node.get("kind", "image") in ("image", "audio", "style"), node["name"]
        assert re.match(r"^[0-9a-f]{40}$", node["commit"]), node["name"]
        assert node["repo"].startswith("https://") and node["licence"] and node["source"], node["name"]
        assert node["nodes"] and all(isinstance(name, str) and name for name in node["nodes"]), node["name"]
        assert node["name"] not in nodes
        nodes.add(node["name"])


LOADERS = {
    "CheckpointLoaderSimple": ("checkpoints", "ckpt_name"),
    "VAELoader": ("vae", "vae_name"),
    "LoadBackgroundRemovalModel": ("background_removal", "bg_removal_name"),
    "IPAdapterModelLoader": ("ipadapter", "ipadapter_file"),
    "CLIPVisionLoader": ("clip_vision", "clip_name"),
    "ControlNetLoader": ("controlnet", "control_net_name"),
    "UNETLoader": ("diffusion_models", "unet_name"),
}


@pytest.mark.parametrize("workflow_file", sorted(comfyui_check.WORKFLOW.parent.glob("*.json")), ids=lambda p: p.name)
def test_every_engine_workflow_loads_only_manifest_models(workflow_file):
    if workflow_file.name.endswith(".inputs.json"):
        pytest.skip("an input map, not a graph")
    workflow = json.loads(workflow_file.read_text(encoding="utf-8"))
    available = {(m["folder"], m["name"]) for m in MANIFEST["models"]}
    loaders = [node for node in workflow.values() if node["class_type"] in LOADERS]
    assert loaders
    for node in loaders:
        folder, field = LOADERS[node["class_type"]]
        assert (folder, node["inputs"][field]) in available


# What no engine graph may hold, by licence (comfyui/CLAUDE.md, "3D models"): RMBG-2.0 (CC BY-NC), nvdiffrast (non-commercial),
# Pixal3D (gated against the EU) and MoGe, which only Pixal3D's template branch loads. Matched in node classes and in every string input,
# so a model file of those names behind a generic loader is caught too.
BANNED_IN_GRAPHS = re.compile(r"rmbg|nvdiff|pixal3d|moge", re.IGNORECASE)


@pytest.mark.parametrize("workflow_file", sorted(comfyui_check.WORKFLOW.parent.glob("*.json")), ids=lambda p: p.name)
def test_no_engine_workflow_holds_a_node_or_file_its_licence_keeps_out(workflow_file):
    if workflow_file.name.endswith(".inputs.json"):
        pytest.skip("an input map, not a graph")
    workflow = json.loads(workflow_file.read_text(encoding="utf-8"))
    for node_id, node in workflow.items():
        assert not BANNED_IN_GRAPHS.search(node["class_type"]), (node_id, node["class_type"])
        for name, value in node["inputs"].items():
            assert not (isinstance(value, str) and BANNED_IN_GRAPHS.search(value)), (node_id, name, value)


def test_the_banned_names_are_caught():
    for name in ("RMBG-2.0.safetensors", "Pixal3DConditioning", "pixal3d_int8_convrot.safetensors", "LoadMoGeModel", "NvdiffrastRender"):
        assert BANNED_IN_GRAPHS.search(name), name


def test_the_3d_models_of_the_manifest_are_the_ones_the_model_workflow_loads():
    workflow = json.loads((comfyui_check.WORKFLOW.parent / "trellis2_model.json").read_text(encoding="utf-8"))
    loaded = {(LOADERS[n["class_type"]][0], n["inputs"][LOADERS[n["class_type"]][1]]) for n in workflow.values() if n["class_type"] in LOADERS}
    models = {(m["folder"], m["name"]) for m in MANIFEST["models"] if m.get("kind") == "model"}
    assert models and models <= loaded
    # Beside them only the image models it draws the picture with and cuts it out by
    assert {(m["folder"], m["name"]) for m in MANIFEST["models"] if m.get("kind", "image") == "image"} == loaded - models


def test_the_style_models_of_the_manifest_are_the_ones_the_style_workflows_load():
    loaded = set()
    for name in ("sdxl_ipadapter", "sdxl_ipadapter_cutout"):
        workflow = json.loads((comfyui_check.WORKFLOW.parent / f"{name}.json").read_text(encoding="utf-8"))
        loaded |= {(LOADERS[n["class_type"]][0], n["inputs"][LOADERS[n["class_type"]][1]]) for n in workflow.values() if n["class_type"] in LOADERS}
    style = {(m["folder"], m["name"]) for m in MANIFEST["models"] if m.get("kind") == "style"}
    assert style and {pair for pair in loaded if pair[0] in ("ipadapter", "clip_vision")} == style


def test_the_structure_models_of_the_manifest_are_the_ones_the_structure_workflows_load():
    loaded = set()
    for name in ("sdxl_controlnet", "sdxl_controlnet_cutout"):
        workflow = json.loads((comfyui_check.WORKFLOW.parent / f"{name}.json").read_text(encoding="utf-8"))
        loaded |= {(LOADERS[n["class_type"]][0], n["inputs"][LOADERS[n["class_type"]][1]]) for n in workflow.values() if n["class_type"] == "ControlNetLoader"}
    structure = {(m["folder"], m["name"]) for m in MANIFEST["models"] if m.get("kind") == "structure"}
    assert structure and loaded == structure


def test_missing_audio_models_only_warn_and_say_what_it_makes(fake):
    for model in MANIFEST["models"]:
        if model.get("kind") == "audio":
            fake.models[model["folder"]].remove(model["name"])
    report = comfyui_check.check(fake.url, MANIFEST)
    assert report["ready"] and report["kinds"] == ["image", "model", "structure", "style"]
    assert any("install --audio" in w for w in report["warnings"])
    assert not any("install --style" in w for w in report["warnings"])


def test_with_every_model_it_makes_images_and_sounds(fake):
    assert comfyui_check.check(fake.url, MANIFEST)["kinds"] == ["audio", "image", "model", "structure", "style"]


def test_missing_3d_models_only_warn_and_name_the_model_flag(fake):
    models = [m for m in MANIFEST["models"] if m.get("kind") == "model"]
    fake.models[models[0]["folder"]].remove(models[0]["name"])
    report = comfyui_check.check(fake.url, MANIFEST)
    assert report["ready"] and report["problems"] == [] and report["kinds"] == ["audio", "image", "structure", "style"]
    assert any("install --model" in w for w in report["warnings"])


def style_parts():
    return [m for m in MANIFEST["models"] if m.get("kind") == "style"], [n for n in MANIFEST["customNodes"] if n.get("kind") == "style"]


def test_a_missing_style_model_only_warns_and_takes_the_style_kind_away(fake):
    models, _ = style_parts()
    fake.models[models[0]["folder"]].remove(models[0]["name"])
    report = comfyui_check.check(fake.url, MANIFEST)
    assert report["ready"] and report["problems"] == [] and report["kinds"] == ["audio", "image", "model", "structure"]
    assert any(w.startswith(f"style model {models[0]['folder']}/{models[0]['name']} is missing") and "install --style" in w
               for w in report["warnings"])


def test_a_missing_style_node_only_warns_and_takes_the_style_kind_away(fake):
    _, nodes = style_parts()
    fake.nodes.clear()
    report = comfyui_check.check(fake.url, MANIFEST)
    assert report["ready"] and report["problems"] == [] and report["kinds"] == ["audio", "image", "model", "structure"]
    assert report["customNodes"] == [{"name": nodes[0]["name"], "kind": "style", "present": False}]
    assert any(w.startswith(f"style custom node {nodes[0]['name']} is missing") and "install --style" in w for w in report["warnings"])
    assert all(m["present"] for m in report["models"])
    fake.nodes.update(nodes[0]["nodes"][:1])  # one class of two is not the node
    assert "style" not in comfyui_check.check(fake.url, MANIFEST)["kinds"]


def test_a_folder_that_answers_404_is_a_problem_for_an_image_model_only(fake):
    models, _ = style_parts()
    fake.missing_folders.add(models[0]["folder"])  # `ipadapter` exists in ComfyUI only once the node is loaded
    fake.nodes.clear()
    report = comfyui_check.check(fake.url, MANIFEST)
    assert report["ready"] and report["problems"] == [] and "style" not in report["kinds"]
    assert any("install --style" in w for w in report["warnings"])
    fake.missing_folders = {"vae"}
    broken = comfyui_check.check(fake.url, MANIFEST)
    assert not broken["ready"] and any("/models/vae" in p for p in broken["problems"]) and broken["kinds"] == []


def structure_models():
    return [m for m in MANIFEST["models"] if m.get("kind") == "structure"]


def test_a_missing_structure_model_only_warns_and_leaves_the_other_kinds(fake):
    model = structure_models()[0]
    fake.models[model["folder"]].remove(model["name"])
    report = comfyui_check.check(fake.url, MANIFEST)
    assert report["ready"] and report["problems"] == [] and report["kinds"] == ["audio", "image", "model", "style"]
    assert f"structure model {model['folder']}/{model['name']} is missing: no structure until artgen_setup.py install --structure" in report["warnings"]
    assert not any("install --style" in w or "install --audio" in w for w in report["warnings"])
    assert [m["present"] for m in report["models"] if m["kind"] == "structure"] == [False]


def test_a_controlnet_folder_that_answers_404_is_a_warning_not_a_problem(fake):
    fake.missing_folders.add(structure_models()[0]["folder"])
    report = comfyui_check.check(fake.url, MANIFEST)
    assert report["ready"] and report["problems"] == [] and "structure" not in report["kinds"]
    assert any("install --structure" in w for w in report["warnings"])
    assert {"audio", "image", "style"} <= set(report["kinds"])


def test_the_report_prints_the_structure_model(fake, capsys):
    model = structure_models()[0]
    comfyui_check.print_report(comfyui_check.check(fake.url, MANIFEST))
    assert f"ok      {model['folder']}/{model['name']} (structure)" in capsys.readouterr().out
    fake.models[model["folder"]].remove(model["name"])
    comfyui_check.print_report(comfyui_check.check(fake.url, MANIFEST))
    out = capsys.readouterr().out
    assert f"MISSING {model['folder']}/{model['name']} (structure)" in out and "makes: audio, image, model, style" in out


def test_the_report_lists_the_custom_nodes_and_prints_them(fake, capsys):
    report = comfyui_check.check(fake.url, MANIFEST)
    assert [(n["name"], n["kind"], n["present"]) for n in report["customNodes"]] == [(n["name"], "style", True) for n in MANIFEST["customNodes"]]
    fake.nodes.clear()
    comfyui_check.print_report(comfyui_check.check(fake.url, MANIFEST))
    out = capsys.readouterr().out
    assert f"MISSING custom node {MANIFEST['customNodes'][0]['name']} (style)" in out and "makes: audio, image" in out


def test_the_sound_workflow_is_a_valid_graph():
    graph = json.loads(comfyui_check.AUDIO_WORKFLOW.read_text(encoding="utf-8"))
    for node_id, node in graph.items():
        for value in node["inputs"].values():
            if isinstance(value, list):
                assert value[0] in graph, f"node {node_id} links to a missing node {value[0]}"
    saves = [n for n in graph.values() if n["class_type"].startswith("SaveAudio")]
    assert len(saves) == 1
    names = {m["name"] for m in MANIFEST["models"] if m.get("kind") == "audio"}
    assert {graph["4"]["inputs"]["ckpt_name"], graph["10"]["inputs"]["clip_name"]} == names
