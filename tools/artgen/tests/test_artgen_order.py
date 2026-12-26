"""artgen_order.py: what an order may be (tools/artgen/ci/order/CLAUDE.md) and what it is written as."""

import base64
import copy
import hashlib
import json
import struct
import sys
import tempfile
from pathlib import Path

import pytest

ARTGEN_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ARTGEN_DIR))

import artgen_comfyui  # noqa: E402
import artgen_cutout  # noqa: E402
import artgen_order  # noqa: E402
import artgen_preset  # noqa: E402
import artgen_service  # noqa: E402
import artgen_store  # noqa: E402
import ci_generate  # noqa: E402
from artgen_generators import GenerationError  # noqa: E402

SKETCH = "artgen/sketches/gem.png"


def png_header(width, height):
    """The start of a PNG that states a size: all that the check of an order reads."""
    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + bytes(4)

    return artgen_order.PNG_MAGIC + chunk(b"IHDR", struct.pack(">II", width, height) + bytes(5)) + chunk(b"IDAT", b"")


def jpeg_header(width, height):
    frame = struct.pack(">BHHB", 8, height, width, 1) + bytes(3)
    return b"\xff\xd8\xff\xc0" + struct.pack(">H", len(frame) + 2) + frame + b"\xff\xda"


def encoded(data):
    return base64.b64encode(data).decode("ascii")


def engine_workflow(name):
    def read(file):
        return json.loads((artgen_comfyui.ENGINE_WORKFLOWS / file).read_text(encoding="utf-8"))

    return {"graph": read(f"{name}.json"), "inputs": read(f"{name}.inputs.json")}


def good_order():
    """An app's own preset over its own graph with a LoRA loader, which runs a sketch through a second graph of its own."""
    plain = engine_workflow("sdxl_basic")
    plain["graph"]["90"] = {"class_type": "LoraLoader", "inputs": {"lora_name": "gems.safetensors"}}
    plain["inputs"]["reference"] = {"structure": "gem_edges"}
    return {
        "app": "match3",
        "preset": "gem",
        "subjects": [{"name": "gem", "text": "a  red\ngem"}, {"name": "rock", "text": "a rock", "preset": "sprite"}],
        "presets": {"gem": {"preset": 1, "workflow": "gem_plain", "prompt": "{subject}", "size": [64, 64], "params": {"steps": 2}}},
        "workflows": {"gem_plain": plain, "gem_edges": engine_workflow("sdxl_controlnet")},
        "files": {SKETCH: encoded(artgen_cutout.encode_png(2, 2, bytes(12)))},
    }


def text_of(data, title="Gems for the board"):
    return f"{title}\n\nartgen-order: 1\n{data if isinstance(data, str) else json.dumps(data, indent=1)}\n"


def test_a_good_order_is_written_as_an_apps_artgen_folder(tmp_path):
    order = artgen_order.parse_order(text_of(good_order()))
    assert (order.app, order.preset) == ("match3", "gem")
    assert [tuple(item) for item in order.items] == [("gem", "", "a red gem"), ("rock", "sprite", "a rock")]
    root = tmp_path / "scratch"
    artgen_order.materialise(order, root)
    preset = artgen_preset.find_preset("gem", root)
    assert preset.source == artgen_preset.SOURCE_APP and preset.workflow.name == "gem_plain"
    assert artgen_comfyui.effective_workflow(preset.workflow, "structure", root).name == "gem_edges"
    assert (root / SKETCH).read_bytes() == order.files[SKETCH]
    assert artgen_preset.find_preset("sprite", root).source == artgen_preset.SOURCE_ENGINE


@pytest.mark.parametrize("name", sorted(path.name.removesuffix(".inputs.json") for path in artgen_comfyui.ENGINE_WORKFLOWS.glob("*.inputs.json")))
def test_an_apps_copy_of_an_engines_workflow_may_travel(name):
    order = artgen_order.parse_order(text_of({"preset": "sprite", "subject": "a gem", "workflows": {name: engine_workflow(name)}}))
    assert list(order.workflows) == [name]


def test_a_text_is_an_order_by_its_marker_line_alone():
    assert artgen_order.is_order("A title\r\n\r\nartgen-order: 1\r\n{}")
    assert artgen_order.is_order("artgen-order: 2")
    assert not artgen_order.is_order("artgen-order: a robot that gives orders")
    assert not artgen_order.is_order("subjects:\n- gem: artgen-order: 1")


def node(data, workflow, node_id):
    return data["workflows"][workflow]["graph"][node_id]["inputs"]


def rename_file(data, path):
    data["files"] = {path: data["files"].pop(SKETCH)}


def picture(data, content):
    data["files"][SKETCH] = encoded(content)


def put(path, value):
    """A change that sets the value at the keys of `path`."""
    def change(data):
        for key in path[:-1]:
            data = data[key]
        data[path[-1]] = value

    return change


def drop(key):
    return lambda data: data.pop(key)


REFUSALS = [
    (put(["extra"], 1), "has no key 'extra'"),
    (drop("preset"), "\"preset\" must be a name"),
    (put(["preset"], "../gem"), "\"preset\" must be a name"),
    (put(["preset"], "gem\n"), "\"preset\" must be a name"),
    (put(["app"], "a/b"), "\"app\""),
    (put(["app"], "nul"), "\"app\""),
    (put(["app"], "inbox"), "\"app\""),
    (put(["subject"], "a gem"), "exactly one of"),
    (drop("subjects"), "exactly one of"),
    (put(["subjects"], []), "at least one"),
    (put(["subjects", 0, "name"], "a gem"), "1 to 48"),
    (put(["subjects", 1, "name"], "GEM"), "listed twice"),
    (put(["subjects", 0, "text"], "x" * 501), "at most 500"),
    (put(["subjects", 0, "text"], "a \x01 gem"), "control characters"),
    (put(["subjects", 0, "preset"], "a/b"), "must be a name"),
    (put(["subjects", 0, "seed"], 1), "has no key 'seed'"),
    (put(["presets"], {f"p{n}": {} for n in range(33)}), "at most 32"),
    (put(["workflows"], {f"w{n}": {} for n in range(17)}), "at most 16"),
    (put(["files"], {f"a{n}.png": "" for n in range(65)}), "at most 64"),
    (put(["presets", "GEM"], {}), "differ only in case"),
    (put(["presets", "con"], {}), "Windows device"),
    (put(["presets", "../x"], {}), "must be a name"),
    (put(["workflows", "lpt1"], {}), "Windows device"),
    (put(["presets", "gem", "workflow"], "../../x"), "\"workflow\""),
    (put(["presets", "gem", "provider"], "gemini"), "cannot spend money"),
    (put(["presets", "gem", "size"], [4097, 64]), "at most 4096"),
    (put(["presets", "gem", "params", "steps"], [1]), "must be a text, a number or a boolean"),
    (put(["presets", "gem", "reference"], {"mode": "structure", "image": "/etc/passwd"}), "not one of the order's"),
    (put(["presets", "gem", "reference"], {"mode": "style", "image": SKETCH, "moreImages": ["a.png"]}), "not one of the order's"),
    (put(["workflows", "gem_edges", "inputs", "reference"], {"init": "../x"}), "must be a name"),
    (put(["workflows", "gem_plain", "graph", "91"], {"class_type": "LoadImageFromUrl", "inputs": {}}), "of the type 'LoadImageFromUrl'"),
    (put(["workflows", "gem_plain", "graph", "91"], ["SaveImage"]), "must be a JSON object"),
    (lambda data: node(data, "gem_plain", "9").update(filename_prefix="../../x"), "plain name"),
    (lambda data: node(data, "gem_plain", "9").update(filename_prefix={"__value__": "../x"}), "plain name"),
    (put(["workflows", "gem_plain", "inputs", "where"], ["9", "filename_prefix"]), "names a file of the machine"),
    (put(["workflows", "gem_edges", "inputs", "other"], ["20", "image"]), "names a file of the machine"),
    (put(["workflows", "gem_edges", "inputs", "prompt"], [["6", "text"], ["20", "image"]]), "names a file of the machine"),
    (lambda data: data["workflows"]["gem_edges"]["inputs"].pop("reference_image"), "would load a file of the machine"),
    (put(["workflows", "gem_plain", "inputs", "seed"], [["3"]]), "[node id, input name]"),
    (put(["workflows", "gem_plain", "inputs", "output"], ["9"]), "must be the id of a node"),
    (lambda data: rename_file(data, "../gem.png"), "relative"),
    (lambda data: rename_file(data, "/tmp/gem.png"), "relative"),
    (lambda data: rename_file(data, "art\\gem.png"), "relative"),
    (lambda data: rename_file(data, "c:gem.png"), "relative"),
    (lambda data: rename_file(data, "art/.gem.png"), "relative"),
    (lambda data: rename_file(data, "art./gem.png"), "relative"),
    (lambda data: rename_file(data, "art/nul.png"), "relative"),
    (lambda data: rename_file(data, "COM1/gem.png"), "relative"),
    (lambda data: rename_file(data, "art/gem.svg"), "no picture by its name"),
    (lambda data: rename_file(data, "artgen/presets/gem.png"), "presets or workflows"),
    (lambda data: rename_file(data, "Artgen/Workflows/gem.png"), "presets or workflows"),
    (put(["files", SKETCH.upper()], encoded(png_header(2, 2))), "differ only in case"),
    (put(["files", f"{SKETCH}/more.png"], encoded(png_header(2, 2))), "a file and a folder"),
    (put(["files", SKETCH], "not base64!"), "not base64"),
    (put(["files", SKETCH], 7), "not base64"),
    (lambda data: picture(data, b"GIF89a"), "no PNG or JPEG"),
    (lambda data: picture(data, png_header(4097, 1)), "at most 4096"),
    (lambda data: picture(data, jpeg_header(1, 4097)), "at most 4096"),
    (lambda data: picture(data, png_header(2, 2)[:-12] + png_header(9000, 9000)[8:]), "no PNG or JPEG"),
    (lambda data: picture(data, jpeg_header(2, 2)[:-2] + jpeg_header(9000, 9000)[2:]), "no PNG or JPEG"),
]


@pytest.mark.parametrize("change, reason", REFUSALS)
def test_a_hostile_order_is_refused_with_the_reason(change, reason):
    data = copy.deepcopy(good_order())
    change(data)
    with pytest.raises(artgen_order.OrderError) as refusal:
        artgen_order.parse_order(text_of(data))
    assert reason in str(refusal.value)


@pytest.mark.parametrize("body, reason", [
    ("{", "not one JSON object"),
    ("{} {}", "not one JSON object"),
    ("[]", "must be a JSON object"),
    ("[" * 100_000, "not one JSON object"),
    (json.dumps({"preset": "p", "subject": "s", "presets": {"p": {"a": [[[[[[[[[[[[[[1]]]]]]]]]]]]]]}}}), "nested more than"),
    ('{"preset": "p", "subject": "s", "presets": {"p": {"params": {"cfg": NaN}}}}', "not finite"),
    ('{"preset": "p", "subject": "a \\ud800 gem"}', "surrogate"),
])
def test_a_text_that_is_no_order_object_is_refused(body, reason):
    with pytest.raises(artgen_order.OrderError) as refusal:
        artgen_order.parse_order(text_of(body))
    assert reason in str(refusal.value)


def test_another_version_is_refused():
    with pytest.raises(artgen_order.OrderError, match="version 2"):
        artgen_order.parse_order("artgen-order: 2\n{}")


def test_materialise_writes_only_into_a_fresh_folder(tmp_path):
    order = artgen_order.parse_order(text_of(good_order()))
    (tmp_path / "other").write_text("kept", encoding="utf-8")
    with pytest.raises(artgen_order.OrderError, match="not an empty folder"):
        artgen_order.materialise(order, tmp_path)
    assert [path.name for path in tmp_path.iterdir()] == ["other"]


def test_materialise_refuses_a_target_outside_its_folder(tmp_path):
    order = artgen_order.Order("", "p", (), {}, {}, {"good.png": b"x", "../out.png": b"x"})
    with pytest.raises(artgen_order.OrderError, match="outside"):
        artgen_order.materialise(order, tmp_path / "scratch")
    assert not (tmp_path / "out.png").exists() and not list((tmp_path / "scratch").iterdir())


@pytest.fixture
def checkout(tmp_path, monkeypatch):
    """The engine's checkout of a job that orders for match3, with its own folder of temporary files."""
    monkeypatch.setenv(ci_generate.APP_ENV, "match3")
    monkeypatch.setenv(artgen_store.RUN_ENV, "7")
    scratch = tmp_path / "temporary"
    scratch.mkdir()
    monkeypatch.setattr(tempfile, "tempdir", str(scratch))
    root = tmp_path / "engine"
    root.mkdir()
    return root


def run(checkout, data, *extra, any_app=True):
    subject = checkout.parent / "entry.txt"
    subject.write_text(text_of(data), encoding="utf-8")
    return ci_generate.main(["--app-root", str(checkout), *(["--any-app"] if any_app else []), "--preset", "sprite", "--count", "1",
                             "--generator", "fake", "--seed", "5", "--subject-file", str(subject), *extra])


def records(checkout):
    folder = checkout / "artgen" / "out" / "ci"
    return {path.name.split("_")[0]: json.loads(path.read_text(encoding="utf-8")) for path in folder.glob("*.artgen.json")}


def temporary_files(checkout):
    return list((checkout.parent / "temporary").iterdir())


def test_a_run_makes_the_orders_objects_with_its_preset_graphs_and_sketch(checkout, capsys):
    data = good_order()
    assert run(checkout, data) == ci_generate.EXIT_OK
    made = records(checkout)
    assert sorted(made) == ["gem", "rock"]
    gem, rock = made["gem"], made["rock"]
    assert (gem["app"], gem["preset"], gem["workflow"], gem["seed"]) == ("match3", "gem", "gem_edges", 5)
    sketch = hashlib.sha256(base64.b64decode(data["files"][SKETCH])).hexdigest()
    assert (gem["reference"]["mode"], gem["reference"]["image"], gem["reference"]["hash"]) == ("structure", SKETCH, sketch)
    assert (rock["preset"], rock["presetSource"], rock["seed"]) == ("sprite", "engine", 6) and "reference" not in rock
    assert "an order: its preset 'gem' replaces --preset sprite" in capsys.readouterr().out.splitlines()
    assert not temporary_files(checkout) and not (checkout / "artgen" / "presets").exists()


def test_an_order_may_name_a_preset_of_the_engine(checkout):
    assert run(checkout, {"preset": "sfx", "subject": "a gem breaking"}) == ci_generate.EXIT_OK
    (record,) = records(checkout).values()
    assert (record["preset"], record["presetSource"], record["app"]) == ("sfx", "engine", "match3")
    assert [path.suffix for path in (checkout / "artgen" / "out" / "ci").glob("*.flac")] == [".flac"]


@pytest.mark.parametrize("change, any_app, reason", [
    (put(["app"], "mahjong"), True, "written for the app 'mahjong'"),
    (put(["app"], "match3"), False, "takes no order"),
    (lambda data: node(data, "gem_plain", "9").update(filename_prefix="../x"), True, "plain name"),
    (put(["preset"], "sprite_gemini"), True, "paid provider"),
    (put(["preset"], "missing"), True, "no preset 'missing'"),
    (put(["presets", "gem", "workflow"], "missing"), True, "no workflow 'missing'"),
])
def test_a_refused_order_writes_nothing(checkout, capsys, change, any_app, reason):
    data = good_order()
    change(data)
    assert run(checkout, data, any_app=any_app) == ci_generate.EXIT_REFUSED
    assert reason in capsys.readouterr().err
    assert not list(checkout.iterdir()) and not artgen_store.root().exists() and not temporary_files(checkout)


def test_the_orders_folder_is_removed_when_the_run_fails(checkout, monkeypatch):
    seen = []

    def fail(*args, **kwargs):
        seen.extend(temporary_files(checkout))
        raise GenerationError("no generator")

    monkeypatch.setattr(artgen_service, "generate", fail)
    assert run(checkout, good_order()) == ci_generate.EXIT_FAILED
    assert seen and not temporary_files(checkout)
