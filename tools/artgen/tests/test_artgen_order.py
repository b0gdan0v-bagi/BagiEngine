"""artgen_order.py: what an order may be (tools/artgen/ci/order/CLAUDE.md) and what it is written as."""

import base64
import copy
import hashlib
import json
import random
import struct
import sys
import tempfile
import zlib
from pathlib import Path

import pytest

ARTGEN_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ARTGEN_DIR))

import artgen  # noqa: E402
import artgen_alpha  # noqa: E402
import artgen_comfyui  # noqa: E402
import artgen_cutout  # noqa: E402
import artgen_order  # noqa: E402
import artgen_order_write  # noqa: E402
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
    pytest.param("{", "not one JSON object", id="cut off"),
    pytest.param("{} {}", "not one JSON object", id="two objects"),
    pytest.param("[]", "must be a JSON object", id="a list"),
    pytest.param("[" * 100_000, "not one JSON object", id="100000 brackets"),
    pytest.param(json.dumps({"preset": "p", "subject": "s", "presets": {"p": {"a": [[[[[[[[[[[[[[1]]]]]]]]]]]]]]}}}),
                 "nested more than", id="deep nesting"),
    pytest.param('{"preset": "p", "subject": "s", "presets": {"p": {"params": {"cfg": NaN}}}}', "not finite", id="NaN"),
    pytest.param('{"preset": "p", "subject": "a \\ud800 gem"}', "surrogate", id="lone surrogate"),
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


def test_an_order_over_the_entrys_limit_runs_only_when_the_caller_allows_it(checkout, capsys):
    long_title = "a long line above the order\n" * (ci_generate.MAX_FILE_BYTES // 20)
    size = len(text_of(good_order(), title=long_title).encode("utf-8"))
    assert size > ci_generate.MAX_FILE_BYTES
    subject = checkout.parent / "long.txt"
    subject.write_text(text_of(good_order(), title=long_title), encoding="utf-8", newline="\n")

    def started(*extra):
        return ci_generate.main(["--app-root", str(checkout), "--any-app", "--preset", "sprite", "--count", "1", "--generator", "fake",
                                 "--subject-file", str(subject), *extra])

    for extra in ((), ("--max-order-bytes", str(size - 1))):
        assert started(*extra) == ci_generate.EXIT_REFUSED
        assert "bytes" in capsys.readouterr().err and not list(checkout.iterdir())
    assert started("--max-order-bytes", str(size)) == ci_generate.EXIT_OK
    # The larger limit is an order's alone
    subject.write_text("a gem " * (ci_generate.MAX_FILE_BYTES // 5), encoding="utf-8")
    assert started("--max-order-bytes", str(size * 4), "--out", str(checkout / "plain")) == ci_generate.EXIT_REFUSED
    assert f"over {ci_generate.MAX_FILE_BYTES} bytes" in capsys.readouterr().err


def test_the_orders_folder_is_removed_when_the_run_fails(checkout, monkeypatch):
    seen = []

    def fail(*args, **kwargs):
        seen.extend(temporary_files(checkout))
        raise GenerationError("no generator")

    monkeypatch.setattr(artgen_service, "generate", fail)
    assert run(checkout, good_order()) == ci_generate.EXIT_FAILED
    assert seen and not temporary_files(checkout)


def write(path, content):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(content if isinstance(content, bytes) else json.dumps(content).encode("utf-8"))


def add_workflow(app, name, content):
    write(app / "artgen" / "workflows" / f"{name}.json", content["graph"])
    write(app / "artgen" / "workflows" / f"{name}.inputs.json", content["inputs"])


def small_png():
    return artgen_cutout.encode_png(2, 2, bytes(12))


def noise(count, seed):
    return random.Random(seed).randbytes(count)


def png_kind(content):
    """(width, height, colour type) of a PNG."""
    return (*struct.unpack(">II", content[16:24]), content[25])


@pytest.fixture
def app(tmp_path):
    """An app with a preset over its own graphs, its own copy of the graph the engine's `sprite` runs, and sketches."""
    root = tmp_path / "My Game"
    plain = engine_workflow("sdxl_basic")
    plain["inputs"]["reference"] = {"structure": "gem_edges"}
    add_workflow(root, "gem_plain", plain)
    add_workflow(root, "gem_edges", engine_workflow("sdxl_controlnet"))
    add_workflow(root, "sdxl_cutout", engine_workflow("sdxl_cutout"))
    add_workflow(root, "unused", engine_workflow("sdxl_basic"))
    write(root / "art" / "shape.png", small_png())
    write(root / "artgen" / "presets" / "gem.json", {
        "preset": 1, "workflow": "gem_plain", "prompt": "{subject}, a gem", "size": [64, 64],
        "reference": {"mode": "structure", "image": "art/shape.png"}})
    write(root / "artgen" / "presets" / "other.json", {"preset": 1, "workflow": "gem_plain", "prompt": "{subject}"})
    for name in ("gem", "unused"):
        write(root / SKETCH.replace("gem", name), small_png())
    write(tmp_path / "subjects.txt", "gems\n\nsubjects:\n- gem: a red gem\n- rock [sprite]: a  rock\n".encode("utf-8"))
    return root


def order_command(app, *extra, what=None):
    out = app.parent / "order.txt"
    what = what or ["--subjects-file", str(app.parent / "subjects.txt")]
    return artgen.main(["order", "--app-root", str(app), "--preset", "gem", "--out", str(out), *what, *extra]), out


def test_an_apps_order_carries_what_the_run_needs_and_runs(app, checkout, capsys, monkeypatch):
    code, out = order_command(app)
    assert code == artgen.EXIT_OK
    order = artgen_order.parse_order(out.read_text(encoding="utf-8"))
    assert (order.app, order.preset) == ("My_Game", "gem")
    assert [tuple(item) for item in order.items] == [("gem", "", "a red gem"), ("rock", "sprite", "a rock")]
    assert sorted(order.presets) == ["gem"], "an engine starter is only named, an unused preset stays"
    assert sorted(order.workflows) == ["gem_edges", "gem_plain", "sdxl_cutout"]
    assert sorted(order.files) == ["art/shape.png", SKETCH]
    told = capsys.readouterr()
    assert not told.out and "--area artgen --tag engine" in told.err and "app = My_Game" in told.err
    monkeypatch.setenv(ci_generate.APP_ENV, "My_Game")
    assert ci_generate.main(["--app-root", str(checkout), "--any-app", "--preset", "sprite", "--count", "1", "--generator",
                             "fake", "--subject-file", str(out)]) == ci_generate.EXIT_OK
    made = records(checkout)
    assert (made["gem"]["reference"]["image"], made["gem"]["workflow"]) == (SKETCH, "gem_edges")
    assert (made["rock"]["preset"], made["rock"]["app"]) == ("sprite", "My_Game")


def test_an_order_without_out_goes_to_stdout_and_takes_the_given_app(app, capsysbinary):
    assert artgen.main(["order", "--app-root", str(app), "--preset", "gem", "--subject", "a \u00e9 gem", "--app",
                        "game"]) == artgen.EXIT_OK
    order = artgen_order.parse_order(capsysbinary.readouterr().out.decode("utf-8"))
    assert (order.app, [item.text for item in order.items]) == ("game", ["a \u00e9 gem"])
    assert sorted(order.files) == ["art/shape.png"]


def test_pictures_of_a_text_over_the_limit_are_halved_until_it_fits(app, capsys):
    side = 301
    grey = bytes(value & 0x3F for value in noise(side * side, 1))
    write(app / SKETCH, artgen_cutout.encode_png(side, side, bytes(value for value in grey for _ in range(3))))
    write(app / "art" / "shape.png", artgen_cutout.encode_png(280, 280, bytes(3 * 280 * 280),
                                                          bytes(value & 0x3F for value in noise(280 * 280, 2))))
    code, out = order_command(app)
    assert code == artgen.EXIT_OK
    assert out.stat().st_size <= artgen_order_write.MAX_ORDER_BYTES
    assert capsys.readouterr().err.count("shrunk ") == 2
    files = artgen_order.parse_order(out.read_text(encoding="utf-8")).files
    assert png_kind(files["art/shape.png"]) == (140, 140, artgen_alpha.COLOUR_RGBA)
    sketch = files[SKETCH]
    assert png_kind(sketch) == (151, 151, artgen_alpha.COLOUR_GREY)
    length = struct.unpack(">I", sketch[33:37])[0]
    rows = zlib.decompress(sketch[41:41 + length])
    # The mean of a 2x2 block, and of the odd last column counted twice
    assert rows[1] == (grey[0] + grey[1] + grey[side] + grey[side + 1] + 2) // 4
    assert rows[151] == (grey[side - 1] + grey[2 * side - 1] + 1) // 2


def huge_noise(app):
    write(app / SKETCH, artgen_cutout.encode_png(600, 600, noise(3 * 600 * 600, 3)))


def unreadable_big_picture(app):
    write(app / SKETCH, png_header(600, 600) + noise(80_000, 4))


def preset_change(**keys):
    def change(app):
        path = app / "artgen" / "presets" / "gem.json"
        write(path, {**json.loads(path.read_text(encoding="utf-8")), **keys})

    return change


def subfolder_prefix(app):
    content = engine_workflow("sdxl_basic")
    content["graph"]["9"]["inputs"]["filename_prefix"] = "gems/%date%"
    content["inputs"]["reference"] = {"structure": "gem_edges"}
    add_workflow(app, "gem_plain", content)


def no_structure_mode(app):
    content = engine_workflow("sdxl_basic")
    del content["inputs"]["reference"]
    add_workflow(app, "gem_plain", content)
    path = app / "artgen" / "presets" / "gem.json"
    data = json.loads(path.read_text(encoding="utf-8"))
    del data["reference"]
    write(path, data)


def listed(*lines):
    return lambda app: write(app.parent / "subjects.txt", "\n".join(lines).encode("utf-8"))


@pytest.mark.parametrize("change, reason", [
    (huge_noise, "no picture above 256 px is left"),
    (unreadable_big_picture, "cannot be read to make it smaller"),
    (preset_change(reference={"mode": "structure", "image": str(ARTGEN_DIR / "shape.png")}), "copy it into the app"),
    (subfolder_prefix, "plain name"),
    (no_structure_mode, "cannot run the reference mode 'structure'"),
    (preset_change(workflow="missing"), "no workflow 'missing'"),
    (lambda app: write(app / SKETCH, b"not a picture"), "is not a PNG, JPEG or WebP"),
    (listed("subjects:", "- gem [sprite_gemini]: a gem"), "paid provider"),
    (listed("subjects:", "- gem [missing]: a gem"), "no preset 'missing'"),
    (listed("subjects:", "- gem: a gem", "- ball [model]: a ball"), "not both"),
    (listed("subjects:", "gem, a gem"), "must be `- name: text`"),
    (listed("a red gem"), "lists no objects"),
])
def test_an_order_the_run_would_refuse_is_not_written(app, capsys, change, reason):
    change(app)
    code, out = order_command(app)
    assert code == artgen.EXIT_USAGE and not out.exists()
    assert reason in capsys.readouterr().err


@pytest.mark.parametrize("extra, reason", [
    (["--app", "inbox"], "\"app\" must be"),
    (["--app", "my game"], "\"app\" must be"),
])
def test_an_order_of_a_bad_app_name_is_not_written(app, capsys, extra, reason):
    code, out = order_command(app, *extra)
    assert code == artgen.EXIT_USAGE and not out.exists()
    assert reason in capsys.readouterr().err


@pytest.mark.parametrize("folder, name", [
    ("BagiEngine-Match3", "BagiEngine-Match3"),
    ("_My Game.old", "My_Game_old"),
    ("con", "app-con"),
    ("...", "app"),
    ("x" * 60, "x" * 40),
])
def test_an_app_folders_name_is_made_one_the_page_takes(folder, name):
    assert artgen_store.fitted_app_name(folder) == name and artgen_store.is_app_name(name)


# The project and the text that the editor's writer (ArtGenOrderWriterTest) is held to as well
EDITOR_FIXTURE = Path(__file__).resolve().parent / "fixtures" / "order_cpp"


def test_the_order_the_editor_is_held_to_is_what_this_writer_writes():
    text = artgen_order_write.write_order(EDITOR_FIXTURE / "app", "hero", subjects_file=EDITOR_FIXTURE / "subjects.txt", app="order_cpp")
    assert text.encode("utf-8") == (EDITOR_FIXTURE / "golden.order").read_bytes()


def test_the_editors_order_parses_and_its_presets_load_where_it_is_materialised(tmp_path):
    order = artgen_order.parse_order((EDITOR_FIXTURE / "golden.order").read_text(encoding="utf-8"))
    artgen_order.materialise(order, tmp_path / "app")
    presets = {name: ci_generate.preset_of(tmp_path / "app", name) for name in (order.preset, *(item.preset for item in order.items if item.preset))}
    assert set(presets) == {"hero", "sprite"} and order.seed is None
    assert (tmp_path / "app" / "artgen" / "sketches" / "gem_red.png").is_file()


@pytest.mark.parametrize("seed", [-1, 2**63, 1.5, True, "7", None])
def test_a_bad_seed_refuses_the_order(seed):
    data = {**good_order(), "seed": seed}
    with pytest.raises(artgen_order.OrderError, match="seed"):
        artgen_order.parse_order(text_of(data))


@pytest.mark.parametrize("extra, first", [([], 41), (["--seed", "7"], 7)])
def test_the_orders_seed_starts_a_run_that_is_given_none(checkout, extra, first):
    subject = checkout.parent / "entry.txt"
    subject.write_text(text_of({**good_order(), "seed": 41}), encoding="utf-8")
    assert ci_generate.main(["--app-root", str(checkout), "--any-app", "--preset", "sprite", "--count", "1", "--generator", "fake",
                             "--subject-file", str(subject), *extra]) == ci_generate.EXIT_OK
    made = records(checkout)
    assert (made["gem"]["seed"], made["rock"]["seed"]) == (first, first + 1)
